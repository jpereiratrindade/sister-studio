#include "xlsx.hpp"
#include <boost/json/src.hpp>
#include <boost/asio.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <sqlite3.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <thread>
#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>
namespace j=boost::json; namespace http=boost::beast::http; namespace net=boost::asio; using tcp=net::ip::tcp;
namespace fs=std::filesystem;
constexpr int port=18015; constexpr auto origin="http://127.0.0.1:18015"; constexpr size_t max_body=128*1024*1024;
struct Bad:std::runtime_error{using runtime_error::runtime_error;};
struct Conflict:std::runtime_error{using runtime_error::runtime_error;};
static const std::array<const char*,12> fields={"kind","hanzi","pinyin","pt","example","example_pt","list","class_related","source_progress","topic","structure","note"};
static const std::set<std::string> modes={"pinyin_pt","pt_pinyin","hanzi_pt","pt_hanzi","example_pt","audio_pt"};
static int64_t now(){return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();}
static std::string str(const j::object& o,const char* key){auto* p=o.if_contains(key);if(!p||!p->is_string())throw Bad(std::string("Campo textual inválido: ")+key);return std::string(p->as_string());}
static int64_t num(const j::object& o,const char* key){auto* p=o.if_contains(key);if(!p||!p->is_int64())throw Bad(std::string("Campo numérico inválido: ")+key);return p->as_int64();}
static int64_t positive(const j::object& o,const char* key){auto n=num(o,key);if(n<1)throw Bad("Identificador inválido");return n;}
static j::object obj(const j::value& v){if(!v.is_object())throw Bad("Objeto JSON esperado");return v.as_object();}
static j::array arr(const j::object& o,const char* key){auto* p=o.if_contains(key);if(!p||!p->is_array())throw Bad(std::string("Lista inválida: ")+key);return p->as_array();}
static j::value parse(const std::string& s){boost::system::error_code ec;auto v=j::parse(s,ec);if(ec)throw Bad("JSON inválido");return v;}
static j::object entry(const j::object& in){j::object out;for(auto k:fields){auto s=str(in,k);if(s.size()>8192||s.find('\0')!=std::string::npos)throw Bad("Campo excede limite ou contém NUL");out[k]=s;}auto kind=str(out,"kind");if((kind!="word"&&kind!="grammar")||str(out,"hanzi").empty()||str(out,"pinyin").empty()||str(out,"pt").empty()||(kind=="grammar"&&str(out,"topic").empty()))throw Bad("Registro incompleto");return out;}
static std::string key(const j::object& e){return str(e,"kind")=="word"?"w:"+str(e,"hanzi"):"g:"+str(e,"topic")+"\n"+str(e,"hanzi");}
static bool wav_ok(const std::string& b);
static std::string unhex(const std::string& s){if(s.size()%2||s.size()>16*1024*1024)throw Bad("Áudio de backup inválido");auto val=[](char c)->int{if(c>='0'&&c<='9')return c-'0';if(c>='A'&&c<='F')return c-'A'+10;if(c>='a'&&c<='f')return c-'a'+10;throw Bad("Áudio de backup inválido");};std::string out;out.reserve(s.size()/2);for(size_t i=0;i<s.size();i+=2)out.push_back(static_cast<char>(val(s[i])*16+val(s[i+1])));return out;}
struct DB;
struct Stmt{
 sqlite3_stmt* p=nullptr;sqlite3* db;
 Stmt(sqlite3* d,const char* sql):db(d){if(sqlite3_prepare_v2(db,sql,-1,&p,nullptr)!=SQLITE_OK)throw std::runtime_error(sqlite3_errmsg(db));}
 ~Stmt(){sqlite3_finalize(p);} Stmt(const Stmt&)=delete;
 void text(int i,const std::string& v){if(sqlite3_bind_text(p,i,v.data(),static_cast<int>(v.size()),SQLITE_TRANSIENT)!=SQLITE_OK)throw std::runtime_error("bind");}
 void number(int i,int64_t v){if(sqlite3_bind_int64(p,i,v)!=SQLITE_OK)throw std::runtime_error("bind");}
 void blob(int i,const std::string& v){if(sqlite3_bind_blob(p,i,v.data(),static_cast<int>(v.size()),SQLITE_TRANSIENT)!=SQLITE_OK)throw std::runtime_error("bind");}
 bool step(){auto rc=sqlite3_step(p);if(rc==SQLITE_ROW)return true;if(rc==SQLITE_DONE)return false;throw std::runtime_error(sqlite3_errmsg(db));}
 int64_t n(int i){return sqlite3_column_int64(p,i);} std::string s(int i){auto* a=sqlite3_column_text(p,i);return a?std::string(reinterpret_cast<const char*>(a),sqlite3_column_bytes(p,i)):"";}
 std::string bytes(int i){auto* a=sqlite3_column_blob(p,i);return a?std::string(reinterpret_cast<const char*>(a),sqlite3_column_bytes(p,i)):"";}
};
struct DB{
 sqlite3* db=nullptr;
 explicit DB(const fs::path& dir){fs::create_directories(dir);fs::permissions(dir,fs::perms::owner_all,fs::perm_options::replace);if(sqlite3_open((dir/"learning.sqlite3").c_str(),&db)!=SQLITE_OK)throw std::runtime_error("Não foi possível abrir SQLite");sqlite3_busy_timeout(db,3000);exec("PRAGMA foreign_keys=ON; PRAGMA journal_mode=WAL; PRAGMA synchronous=FULL;");{Stmt s(db,"PRAGMA user_version");s.step();if(s.n(0)>1)throw std::runtime_error("Banco de versão futura");}exec("CREATE TABLE IF NOT EXISTS entries(id INTEGER PRIMARY KEY AUTOINCREMENT, identity TEXT NOT NULL UNIQUE, data TEXT NOT NULL); CREATE TABLE IF NOT EXISTS progress(entry_id INTEGER NOT NULL REFERENCES entries(id) ON DELETE CASCADE, mode TEXT NOT NULL, attempts INTEGER NOT NULL, correct INTEGER NOT NULL, streak INTEGER NOT NULL, due INTEGER NOT NULL, last INTEGER NOT NULL, PRIMARY KEY(entry_id,mode)); CREATE TABLE IF NOT EXISTS meta(k TEXT PRIMARY KEY,v TEXT NOT NULL); CREATE TABLE IF NOT EXISTS audio(entry_id INTEGER PRIMARY KEY REFERENCES entries(id) ON DELETE CASCADE, wav BLOB NOT NULL); PRAGMA user_version=1;");}
 ~DB(){sqlite3_close(db);}
 void exec(const char* sql){char* error=nullptr;if(sqlite3_exec(db,sql,nullptr,nullptr,&error)!=SQLITE_OK){std::string s=error?error:"SQLite";sqlite3_free(error);throw std::runtime_error(s);}}
 template<class F> auto tx(F f){exec("BEGIN IMMEDIATE");try{auto r=f();exec("COMMIT");return r;}catch(...){exec("ROLLBACK");throw;}}
 bool exists(int64_t id){Stmt s(db,"SELECT id FROM entries WHERE id=?");s.number(1,id);return s.step();}
 int64_t find(const std::string& k){Stmt s(db,"SELECT id FROM entries WHERE identity=?");s.text(1,k);return s.step()?s.n(0):0;}
 void setmeta(const char* k,const j::value& v){Stmt s(db,"INSERT INTO meta VALUES(?,?) ON CONFLICT(k) DO UPDATE SET v=excluded.v");s.text(1,k);s.text(2,j::serialize(v));s.step();}
 j::value getmeta(const char* k){Stmt s(db,"SELECT v FROM meta WHERE k=?");s.text(1,k);return s.step()?parse(s.s(0)):j::object{};}
 int64_t save(const j::object& e,int64_t id=0){auto k=key(e);auto existing=find(k);if(id && existing && existing!=id)throw Conflict("Registro com essa identidade já existe");if(id){if(!exists(id))throw Bad("Registro não encontrado");Stmt s(db,"UPDATE entries SET identity=?,data=? WHERE id=?");s.text(1,k);s.text(2,j::serialize(e));s.number(3,id);s.step();}else{Stmt s(db,"INSERT INTO entries(identity,data) VALUES(?,?)");s.text(1,k);s.text(2,j::serialize(e));s.step();id=sqlite3_last_insert_rowid(db);}return id;}
 j::object state(){j::array entries,progress;Stmt e(db,"SELECT id,data,EXISTS(SELECT 1 FROM audio WHERE entry_id=entries.id) FROM entries ORDER BY id");while(e.step()){auto a=obj(parse(e.s(1)));a["id"]=e.n(0);a["has_audio"]=bool(e.n(2));entries.emplace_back(std::move(a));}Stmt p(db,"SELECT entry_id,mode,attempts,correct,streak,due,last FROM progress ORDER BY entry_id,mode");while(p.step())progress.emplace_back(j::object{{"id",p.n(0)},{"mode",p.s(1)},{"attempts",p.n(2)},{"correct",p.n(3)},{"streak",p.n(4)},{"due",p.n(5)},{"last",p.n(6)}});return {{"schema","sister.learning/1"},{"entries",std::move(entries)},{"progress",std::move(progress)},{"provenance",getmeta("provenance")},{"now",now()}};}
 j::object backup(){auto result=state();j::array audio;Stmt q(db,"SELECT entry_id,hex(wav) FROM audio ORDER BY entry_id");while(q.step())audio.emplace_back(j::object{{"id",q.n(0)},{"wav_hex",q.s(1)}});result["audio"]=std::move(audio);return result;}
 void audio_save(int64_t id,const std::string& wav){if(!exists(id)||!wav_ok(wav))throw Bad("Selecione WAV RIFF de até 8 MiB");Stmt t(db,"SELECT COALESCE(sum(length(wav)),0) FROM audio WHERE entry_id<>?");t.number(1,id);t.step();if(t.n(0)+static_cast<int64_t>(wav.size())>32*1024*1024)throw Bad("Limite total de referências: 32 MiB");Stmt q(db,"INSERT INTO audio VALUES(?,?) ON CONFLICT(entry_id) DO UPDATE SET wav=excluded.wav");q.number(1,id);q.blob(2,wav);q.step();}
 j::object import(const j::object& input){return tx([&]{auto a=arr(input,"entries");if(a.size()>10000)throw Bad("Máximo de 10000 registros por importação");int added=0,updated=0;for(auto& v:a){auto e=entry(obj(v));auto id=find(key(e));save(e,id);id?++updated:++added;}setmeta("provenance",input.at("provenance"));return j::object{{"added",added},{"updated",updated}};});}
 void putprogress(const j::object& o){auto id=positive(o,"id");auto mode=str(o,"mode");auto a=num(o,"attempts"),c=num(o,"correct"),s=num(o,"streak"),d=num(o,"due"),l=num(o,"last");if(!modes.contains(mode)||!exists(id)||a<1||a>1000000||c<0||c>a||s<0||s>c||d<0||d>4102444800LL||l<0||l>4102444800LL)throw Bad("Histórico inválido");Stmt q(db,"INSERT INTO progress VALUES(?,?,?,?,?,?,?) ON CONFLICT(entry_id,mode) DO UPDATE SET attempts=excluded.attempts,correct=excluded.correct,streak=excluded.streak,due=excluded.due,last=excluded.last");q.number(1,id);q.text(2,mode);q.number(3,a);q.number(4,c);q.number(5,s);q.number(6,d);q.number(7,l);q.step();}
 j::object rate(const j::object& o){return tx([&]{auto id=positive(o,"id");auto mode=str(o,"mode");auto rating=num(o,"rating");if(!modes.contains(mode)||!exists(id)||rating<0||rating>2)throw Bad("Avaliação inválida");int64_t a=0,c=0,s=0;{Stmt q(db,"SELECT attempts,correct,streak FROM progress WHERE entry_id=? AND mode=?");q.number(1,id);q.text(2,mode);if(q.step()){a=q.n(0);c=q.n(1);s=q.n(2);}}++a;if(rating==2){++c;++s;}else s=0;int64_t interval=rating==0?600:rating==1?86400:86400*(1LL<<std::min<int64_t>(s-1,6));auto t=now();j::object p{{"id",id},{"mode",mode},{"attempts",a},{"correct",c},{"streak",s},{"due",t+interval},{"last",t}};putprogress(p);return p;});}
 j::object restore(const j::object& o){if(str(o,"schema")!="sister.learning/1")throw Bad("Backup incompatível");auto es=arr(o,"entries"),ps=arr(o,"progress");if(es.size()>10000||ps.size()>60000||!o.if_contains("provenance")||!o.at("provenance").is_object())throw Bad("Backup excede limites");return tx([&]{exec("DELETE FROM entries; DELETE FROM meta;");std::set<int64_t> ids;for(auto& v:es){auto a=obj(v);auto id=positive(a,"id");if(!ids.insert(id).second)throw Bad("ID duplicado");auto e=entry(a);if(find(key(e)))throw Bad("Identidade duplicada");Stmt q(db,"INSERT INTO entries(id,identity,data) VALUES(?,?,?)");q.number(1,id);q.text(2,key(e));q.text(3,j::serialize(e));q.step();}std::set<std::pair<int64_t,std::string>> seen;for(auto& v:ps){auto p=obj(v);if(!seen.emplace(positive(p,"id"),str(p,"mode")).second)throw Bad("Histórico duplicado");putprogress(p);}std::set<int64_t> audio_ids;if(o.if_contains("audio")){for(auto& v:arr(o,"audio")){auto a=obj(v);auto id=positive(a,"id");if(!audio_ids.insert(id).second)throw Bad("Áudio duplicado");audio_save(id,unhex(str(a,"wav_hex")));}}setmeta("provenance",o.at("provenance"));return j::object{{"restored",es.size()}};});}
};
static std::string readfile(const fs::path& p){std::ifstream f(p,std::ios::binary);if(!f)throw std::runtime_error("Asset ausente");return {std::istreambuf_iterator<char>(f),{}};}
static bool wav_ok(const std::string& b){return b.size()>=44&&b.size()<=8*1024*1024&&b.substr(0,4)=="RIFF"&&b.substr(8,4)=="WAVE";}
// Explicit local preview, not a validated pedagogical reference. No shell/network.
static std::string synth(const std::string& text){
 if(text.empty()||text.size()>2048)throw Bad("Texto longo demais para prévia local");
 struct Temp {char path[40]="/tmp/sister-learning-XXXXXX";int fd=mkstemp(path);Temp(){if(fd<0)throw std::runtime_error("tempfile");}~Temp(){if(fd>=0)close(fd);unlink(path);} } in,out;
 size_t n=0;while(n<text.size()){auto k=write(in.fd,text.data()+n,text.size()-n);if(k<=0)throw std::runtime_error("tempfile write");n+=static_cast<size_t>(k);}lseek(in.fd,0,SEEK_SET);
 pid_t pid=fork();if(pid<0)throw std::runtime_error("fork");if(pid==0){dup2(in.fd,STDIN_FILENO);int nullfd=open("/dev/null",O_WRONLY);if(nullfd>=0){dup2(nullfd,STDOUT_FILENO);dup2(nullfd,STDERR_FILENO);}close(in.fd);close(out.fd);execlp("espeak-ng","espeak-ng","-v","cmn","-w",out.path,"--stdin",(char*)nullptr);execlp("espeak","espeak","-v","zh","-w",out.path,"--stdin",(char*)nullptr);_exit(127);}
 int status=0;bool done=false;for(int i=0;i<100;++i){auto r=waitpid(pid,&status,WNOHANG);if(r==pid){done=true;break;}if(r<0)break;std::this_thread::sleep_for(std::chrono::milliseconds(50));}if(!done){kill(pid,SIGKILL);waitpid(pid,&status,0);throw Bad("Síntese local não respondeu");}if(!WIFEXITED(status)||WEXITSTATUS(status)!=0)throw Bad("Voz local indisponível; instale eSpeak NG com mandarim");if(fs::file_size(out.path)>8*1024*1024)throw Bad("Prévia de áudio extensa");auto wav=readfile(out.path);if(!wav_ok(wav))throw Bad("Voz local não produziu WAV");return wav;
}
static int64_t path_id(const std::string& s,const std::string& prefix){if(!s.starts_with(prefix))throw Bad("Rota inválida");auto t=s.substr(prefix.size());if(t.empty()||t.size()>18||!std::all_of(t.begin(),t.end(),[](char c){return c>='0'&&c<='9';}))throw Bad("ID inválido");auto id=std::stoll(t);if(id<1)throw Bad("ID inválido");return id;}
using Response=http::response<http::string_body>;using Request=http::request<http::string_body>;
static Response response(http::status code,std::string body,std::string type="application/json; charset=utf-8"){
 Response r{code,11};r.set(http::field::content_type,type);r.set(http::field::cache_control,"no-store");r.set("X-Content-Type-Options","nosniff");r.set("X-Frame-Options","DENY");r.set("Referrer-Policy","no-referrer");r.set("Content-Security-Policy","default-src 'none'; script-src 'self'; style-src 'self'; img-src 'self' data:; media-src 'self' blob:; connect-src 'self'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'");r.keep_alive(false);r.body()=std::move(body);r.prepare_payload();return r;}
static Response json(j::value v,http::status code=http::status::ok){return response(code,j::serialize(v));}
static Response route(const Request& req,DB& db,const fs::path& web){
 if(req[http::field::host]!="127.0.0.1:18015")return json(j::object{{"error","Host inválido"}},http::status::forbidden);
 auto p=std::string(req.target());auto m=req.method();if(m!=http::verb::get && (req[http::field::origin]!=origin||req["X-Sister-Learning"]!="1"))return json(j::object{{"error","Origem não autorizada"}},http::status::forbidden);
 if(m==http::verb::get){if(p=="/"||p=="/index.html")return response(http::status::ok,readfile(web/"index.html"),"text/html; charset=utf-8");if(p=="/learning.js")return response(http::status::ok,readfile(web/"learning.js"),"text/javascript; charset=utf-8");if(p=="/learning.css")return response(http::status::ok,readfile(web/"learning.css"),"text/css; charset=utf-8");if(p=="/panda.svg")return response(http::status::ok,readfile(web/"panda.svg"),"image/svg+xml");if(p=="/api/health")return json(j::object{{"module","learning"},{"status","ready"}});if(p=="/api/state")return json(db.state());if(p=="/api/backup")return json(db.backup());}
 if(p.starts_with("/api/audio/")){auto id=path_id(p,"/api/audio/");if(!db.exists(id))throw Bad("Registro não encontrado");if(m==http::verb::get){Stmt q(db.db,"SELECT wav FROM audio WHERE entry_id=?");q.number(1,id);if(!q.step())return json(j::object{{"error","Sem áudio"}},http::status::not_found);return response(http::status::ok,q.bytes(0),"audio/wav");}if(m==http::verb::post){db.audio_save(id,req.body());return json(j::object{{"ok",true}});}}
 if(m==http::verb::post){if(p=="/api/speech"){auto o=obj(parse(req.body()));auto id=positive(o,"id");Stmt q(db.db,"SELECT data FROM entries WHERE id=?");q.number(1,id);if(!q.step())throw Bad("Registro não encontrado");return response(http::status::ok,synth(str(obj(parse(q.s(0))),"hanzi")),"audio/wav");}if(p=="/api/import"){try{return json(db.import(learning::read_xlsx(req.body())));}catch(const std::exception&){throw Bad("XLSX inválido ou incompatível; confira as abas, cabeçalhos e duplicatas");}}auto o=obj(parse(req.body()));if(p=="/api/rate")return json(db.rate(o));if(p=="/api/restore")return json(db.restore(o));if(p=="/api/entry"){auto id=o.if_contains("id")?positive(o,"id"):0;auto e=entry(o);if(!id&&db.find(key(e)))throw Conflict("Registro já existente");return json(j::object{{"id",db.save(e,id)}});}}
 return json(j::object{{"error","Rota não encontrada"}},http::status::not_found);
}
int main(int argc,char** argv){try{umask(0077);if(argc!=3){std::cerr<<"Uso: sister_learning <data-dir> <web-dir>\n";return 2;}DB db(argv[1]);fs::path web=argv[2];readfile(web/"index.html");net::io_context io;tcp::acceptor accept(io,{net::ip::make_address("127.0.0.1"),port});std::cout<<"Learning: "<<origin<<std::endl;for(;;){tcp::socket sock(io);accept.accept(sock);try{boost::beast::tcp_stream stream(std::move(sock));timeval timeout{5,0};setsockopt(stream.socket().native_handle(),SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout));setsockopt(stream.socket().native_handle(),SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof(timeout));boost::beast::flat_buffer b;http::request_parser<http::string_body> parser;parser.body_limit(max_body);parser.header_limit(16384);boost::system::error_code ec;http::read(stream,b,parser,ec);if(ec)continue;auto req=parser.release();Response r;try{r=route(req,db,web);}catch(const Conflict& e){r=json(j::object{{"error",e.what()}},http::status::conflict);}catch(const Bad& e){r=json(j::object{{"error",e.what()}},http::status::bad_request);}catch(const std::exception&){r=json(j::object{{"error","Falha local; operação não concluída"}},http::status::internal_server_error);}http::write(stream,r,ec);stream.socket().shutdown(tcp::socket::shutdown_both,ec);}catch(const std::exception&){}}}catch(const std::exception& e){std::cerr<<"Learning: "<<e.what()<<'\n';return 1;}}
