#include "xlsx.hpp"
#include <archive.h>
#include <archive_entry.h>
#include <libxml/parser.h>
#include <libxml/tree.h>
#include <algorithm>
#include <array>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <vector>
namespace learning {
namespace j = boost::json;
using Row = std::vector<std::string>;
using Files = std::map<std::string,std::string>;
using Doc = std::unique_ptr<xmlDoc, decltype(&xmlFreeDoc)>;
static bool is(xmlNode* n,const char* name){return n && n->type==XML_ELEMENT_NODE && xmlStrEqual(n->name,BAD_CAST name);}
static std::string prop(xmlNode* n,const char* name){ auto* p=xmlGetProp(n,BAD_CAST name); std::string s=p?reinterpret_cast<const char*>(p):"";xmlFree(p);return s; }
static std::string content(xmlNode* n){auto* p=xmlNodeGetContent(n);std::string s=p?reinterpret_cast<const char*>(p):"";xmlFree(p);return s;}
static xmlNode* child(xmlNode* n,const char* name){for(auto* c=n?n->children:nullptr;c;c=c->next)if(is(c,name))return c;return nullptr;}
static void collect(xmlNode* n,const char* name,std::vector<xmlNode*>& out){for(;n;n=n->next){if(is(n,name))out.push_back(n);collect(n->children,name,out);}}
static std::vector<xmlNode*> nodes(xmlNode* n,const char* name){std::vector<xmlNode*> out;collect(n,name,out);return out;}
static Doc parse(const Files& f,const std::string& path){auto it=f.find(path);if(it==f.end())throw std::runtime_error("XLSX: parte ausente: "+path);auto& s=it->second;if(s.find("<!DOCTYPE")!=std::string::npos || s.find('\0')!=std::string::npos)throw std::runtime_error("XLSX: XML não permitido");Doc d(xmlReadMemory(s.data(),static_cast<int>(s.size()),nullptr,nullptr,XML_PARSE_NONET|XML_PARSE_NOERROR|XML_PARSE_NOWARNING),xmlFreeDoc);if(!d||d->intSubset||d->extSubset)throw std::runtime_error("XLSX: XML inválido");return d;}
static Files unzip(std::string_view data){
 std::unique_ptr<archive,decltype(&archive_read_free)> a(archive_read_new(),archive_read_free);
 archive_read_support_filter_none(a.get());archive_read_support_format_zip(a.get());
 if(archive_read_open_memory(a.get(),data.data(),data.size())!=ARCHIVE_OK)throw std::runtime_error("XLSX: ZIP inválido");
 Files f;archive_entry* e=nullptr;size_t total=0,count=0;int rc;
 while((rc=archive_read_next_header(a.get(),&e))==ARCHIVE_OK){
  if(++count>512)throw std::runtime_error("XLSX: excesso de partes");
  const char* raw=archive_entry_pathname(e);std::string p=raw?raw:"";
  if(!p.starts_with("xl/")||!(p.ends_with(".xml")||p.ends_with(".rels"))||archive_entry_filetype(e)!=AE_IFREG){archive_read_data_skip(a.get());continue;}
  std::string s;std::array<char,8192> b{};la_ssize_t n;
  while((n=archive_read_data(a.get(),b.data(),b.size()))>0){total+=static_cast<size_t>(n);if(total>32*1024*1024||s.size()+n>8*1024*1024)throw std::runtime_error("XLSX: limite de expansão");s.append(b.data(),n);}
  if(n<0||!f.emplace(p,std::move(s)).second)throw std::runtime_error("XLSX: parte inválida/duplicada");
 }
 if(rc!=ARCHIVE_EOF)throw std::runtime_error("XLSX: ZIP truncado");
 return f;
}
static std::string rich(xmlNode* n){std::string s;for(auto* t:nodes(n?n->children:nullptr,"t"))s+=content(t);return s;}
static std::vector<Row> rows(const Files& f,const std::string& path,const std::vector<std::string>& shared){
 auto d=parse(f,path);std::vector<Row> result;auto* data=child(xmlDocGetRootElement(d.get()),"sheetData");if(!data)throw std::runtime_error("XLSX: planilha inválida");
 for(auto* r=data->children;r;r=r->next){if(!is(r,"row"))continue;Row row(16);bool any=false;for(auto* c=r->children;c;c=c->next){if(!is(c,"c"))continue;auto ref=prop(c,"r");size_t col=0,k=0;while(k<ref.size()&&ref[k]>='A'&&ref[k]<='Z'){col=col*26+ref[k++]-'A'+1;if(col>16)break;}if(col<1||col>16)continue;auto type=prop(c,"t");auto* v=child(c,"v");std::string s=v?content(v):"";if(type=="s"&&!s.empty()){size_t pos=0;auto idx=std::stoul(s,&pos);if(pos!=s.size()||idx>=shared.size())throw std::runtime_error("XLSX: referência de texto inválida");s=shared[idx];}else if(type=="inlineStr")s=rich(child(c,"is"));if(s.size()>8192)throw std::runtime_error("XLSX: célula extensa");row[col-1]=s;any|=!s.empty();}if(any)result.push_back(std::move(row));if(result.size()>20000)throw std::runtime_error("XLSX: excesso de linhas");}return result;
}
static std::vector<Row> select(const std::vector<Row>& rows,const Row& headers){if(rows.empty())throw std::runtime_error("XLSX: aba vazia");std::vector<size_t> cols;for(auto& h:headers){auto it=std::find(rows.front().begin(),rows.front().end(),h);if(it==rows.front().end())throw std::runtime_error("XLSX: coluna ausente: "+h);cols.push_back(it-rows.front().begin());}std::vector<Row> out;for(size_t i=1;i<rows.size();++i){Row r;for(auto col:cols)r.push_back(rows[i][col]);if(std::any_of(r.begin(),r.end(),[](auto& s){return !s.empty();}))out.push_back(std::move(r));}return out;}
static j::array notes(const std::vector<Row>& rows){j::array out;for(auto r:rows){while(!r.empty()&&r.back().empty())r.pop_back();j::array a;for(auto& s:r)a.emplace_back(s);out.emplace_back(std::move(a));}return out;}
j::object read_xlsx(std::string_view bytes){
 auto f=unzip(bytes);auto w=parse(f,"xl/workbook.xml"), rel=parse(f,"xl/_rels/workbook.xml.rels");std::map<std::string,std::string> targets,sheets;
 for(auto* n:nodes(xmlDocGetRootElement(rel.get()),"Relationship")){if(prop(n,"TargetMode")=="External")continue;auto t=prop(n,"Target");auto p=(t.starts_with('/')?std::filesystem::path(t.substr(1)):std::filesystem::path("xl")/t).lexically_normal().generic_string();if(p.starts_with("xl/worksheets/")&&p.ends_with(".xml"))targets[prop(n,"Id")]=p;}
 for(auto* n:nodes(xmlDocGetRootElement(w.get()),"sheet")){auto* q=xmlGetNsProp(n,BAD_CAST "id",BAD_CAST "http://schemas.openxmlformats.org/officeDocument/2006/relationships");std::string id=q?reinterpret_cast<char*>(q):"";xmlFree(q);if(targets.contains(id))sheets[prop(n,"name")]=targets.at(id);}
 std::vector<std::string> shared;if(f.contains("xl/sharedStrings.xml")){auto d=parse(f,"xl/sharedStrings.xml");for(auto* n:nodes(xmlDocGetRootElement(d.get()),"si"))shared.push_back(rich(n));}
 auto sheet=[&](const std::string& name){if(!sheets.contains(name))throw std::runtime_error("XLSX: aba ausente: "+name);return rows(f,sheets.at(name),shared);};
 j::array entries;std::set<std::string> seen;
 for(auto& r:select(sheet("Banco de vocabulário"),{"Hanzi","Pinyin","Português","Exemplo em mandarim","Tradução do exemplo","Lista","Relacionado às aulas","Meu progresso"})){if(r[0].empty()||r[1].empty()||r[2].empty()||!seen.insert(r[0]).second)throw std::runtime_error("XLSX: palavra incompleta ou Hanzi duplicado: "+r[0]);entries.emplace_back(j::object{{"kind","word"},{"hanzi",r[0]},{"pinyin",r[1]},{"pt",r[2]},{"example",r[3]},{"example_pt",r[4]},{"list",r[5]},{"class_related",r[6]},{"source_progress",r[7]},{"topic",""},{"structure",""},{"note",""}});}
 seen.clear();for(auto& r:select(sheet("Gramática e frases"),{"Tema","Estrutura","Exemplo em mandarim","Pinyin da frase","Tradução","Observação"})){if(r[0].empty()||r[2].empty()||r[3].empty()||r[4].empty()||!seen.insert(r[0]+"\n"+r[2]).second)throw std::runtime_error("XLSX: frase incompleta ou duplicada");entries.emplace_back(j::object{{"kind","grammar"},{"hanzi",r[2]},{"pinyin",r[3]},{"pt",r[4]},{"example",""},{"example_pt",""},{"list",""},{"class_related",""},{"source_progress",""},{"topic",r[0]},{"structure",r[1]},{"note",r[5]}});}
 j::object provenance;for(auto name:{"Leia primeiro","Fontes e conferência"})if(sheets.contains(name))provenance[name]=notes(sheet(name));
 if(entries.empty())throw std::runtime_error("XLSX: sem registros");
 return {{"entries",std::move(entries)},{"provenance",std::move(provenance)}};
}
}
