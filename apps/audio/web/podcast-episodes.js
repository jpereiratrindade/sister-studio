'use strict';
class PodcastEpisodes {
  constructor(host) {
    this.host = host; this.current = null; this.dirty = false; this.ready = false;
    this.home = document.getElementById('episodes-home');
    document.getElementById('new-episode').onclick = () => this.run(() => this.create());
    document.getElementById('open-episode').onclick = () => this.run(async () => { await this.prepare(); await this.showHome(); });
    document.getElementById('save-episode').onclick = () => this.run(async () => { await this.save(); await this.showHome(); });
    document.getElementById('duplicate-episode').onclick = () => this.run(() => this.duplicate());
    document.getElementById('rename-episode').onclick = () => { document.getElementById('title').focus(); document.getElementById('title').select(); };
    document.getElementById('home-new-episode').onclick = () => this.run(() => this.create());
    document.getElementById('resume-episode').onclick = () => this.enterEdit();
    document.getElementById('podcast-home-link').onclick = () => this.run(async () => { await this.prepare(); await this.showHome(); });
    document.getElementById('episode-search').oninput = () => this.filter();
    document.getElementById('episode-type-filter').onchange = () => this.filter();
    document.getElementById('episode-sort').onchange = () => this.sort();
    document.getElementById('save-as-episode').onclick = () => this.run(() => this.duplicate());
    this.confirm = document.getElementById('episode-delete-dialog');
    document.getElementById('cancel-delete-episode').onclick = () => this.confirm.close();
    document.getElementById('confirm-delete-episode').onclick = () => this.run(() => this.remove());
    document.querySelectorAll('input[name="episode-mode"]').forEach(input => input.onchange = () => {
      document.getElementById('output').value = input.value;
      this.host.changed(); this.mode();
    });
    window.addEventListener('beforeunload', event => { if (this.dirty) { event.preventDefault(); event.returnValue = ''; } });
    this.status('Rascunho recuperado nesta aba');
  }
  async run(action) { try { if (!this.ready) throw new Error('Aguarde o carregamento dos episódios.'); await action(); } catch (error) { this.host.notice(error.message); document.getElementById('episodes-error').textContent = error.message; } }
  enterEdit() {
    this.home.hidden = true; document.getElementById('episode-workspace').hidden = false;
    document.getElementById('podcast-home-link').classList.remove('selected');
    document.getElementById('podcast-home-link').removeAttribute('aria-current');
    const heading=document.querySelector('#episode-workspace h1'); heading.tabIndex=-1; heading.focus({preventScroll:true});
  }
  async showHome() {
    if (this.host.busy()) throw new Error('Aguarde ou interrompa a montagem antes de voltar à lista.');
    this.host.stop?.(); document.getElementById('episode-workspace').hidden = true; this.home.hidden = false;
    document.getElementById('resume-episode').hidden = !this.dirty;
    document.getElementById('podcast-home-link').classList.add('selected');
    document.getElementById('podcast-home-link').setAttribute('aria-current','page');
    await this.list(); this.home.scrollIntoView({block:'start'});
    const heading=document.getElementById('episodes-title'); heading.tabIndex=-1; heading.focus({preventScroll:true});
  }
  status(message, state = '') { const node = document.getElementById('episode-save-status'); node.textContent = message; node.dataset.state = state; }
  reference() { sessionStorage.setItem('podcast.episode', JSON.stringify({id:this.current?.id, version:this.current?.version, dirty:this.dirty})); }
  mode() {
    const value = document.getElementById('output').value;
    document.querySelectorAll('input[name="episode-mode"]').forEach(input => input.checked = input.value === value);
    document.getElementById('episode-name').textContent = document.getElementById('title').value || 'Episódio sem título';
    document.getElementById('episode-format-help').textContent = value === 'video' ? 'Vídeo: importe gravações, edite imagem e voz e exporte MP4.' : 'Áudio: organize as falas e exporte WAV, MP3 e OGG.';
  }
  mark() {
    this.mode(); if (!this.ready) return;
    this.dirty = this.host.snapshot() !== this.saved;
    this.reference(); clearTimeout(this.timer);
    this.status(this.dirty ? 'Alterações não salvas' : 'Salvo no servidor', this.dirty ? 'pending' : 'saved');
    if (this.dirty && !this.conflict) this.timer = setTimeout(() => this.run(() => this.save()), 1000);
  }
  async save() {
    clearTimeout(this.timer);
    if (this.saving) { await this.saving; if (this.dirty) return this.save(); return; }
    const snapshot = this.host.snapshot();
    if (snapshot === this.saved && this.current) return;
    this.status('Salvando…', 'pending');
    this.saving = (async () => {
      try {
        const result = await this.host.api(this.current ? `/episodes/${this.current.id}` : '/episodes', {
          method:this.current ? 'PUT' : 'POST', headers:{'Content-Type':'application/json'},
          body:JSON.stringify({version:this.current?.version, recipe:JSON.parse(snapshot)})
        });
        this.current = result; this.saved = snapshot; this.conflict = false;
        this.dirty = this.host.snapshot() !== snapshot; this.reference();
        this.status(this.dirty ? 'Alterações pendentes' : `Salvo às ${new Date().toLocaleTimeString('pt-BR',{hour:'2-digit',minute:'2-digit'})}`, this.dirty ? 'pending' : 'saved');
      } catch (error) {
        this.conflict = error.status === 409; this.dirty = true; this.reference();
        this.status(this.conflict ? 'Conflito entre abas · reabra ou salve como novo' : 'Falha ao salvar · clique em Salvar para tentar novamente', 'error');
        throw error;
      } finally { this.saving = null; }
    })();
    await this.saving;
    if (this.dirty) return this.save();
    if (!this.home.hidden) await this.list();
  }
  async init() {
    let reference; try { reference = JSON.parse(sessionStorage.getItem('podcast.episode')); } catch {}
    if (reference?.id) {
      try {
        const record = await this.host.api(`/episodes/${reference.id}`);
        this.current = record;
        if (reference.dirty) { this.current.version = reference.version; this.saved = undefined; this.dirty = true; }
        else { this.host.apply(record.recipe); this.saved = this.host.snapshot(); }
      } catch (error) { this.host.notice(error.message); }
    }
    this.ready = true; this.mode();
    if (this.current && !this.dirty) this.status('Salvo no servidor', 'saved');
    else if (reference?.dirty || JSON.parse(this.host.snapshot()).clips.length) this.mark();
    if (this.host.busy()) this.enterEdit(); else await this.showHome();
  }
  checkSwitch() { if (this.host.busy()) throw new Error('Aguarde ou interrompa a montagem antes de trocar de episódio.'); }
  async prepare() { this.checkSwitch(); if (this.saving) await this.saving; if (this.dirty) await this.save(); }
  async create() {
    await this.prepare();
    const recipe = {asset_ids:[],title:'Novo episódio',output:'audio',target_lufs:-16,true_peak:-1.5,channels:1,fade_ms:5,clips:[]};
    const record = await this.host.api('/episodes',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({recipe})});
    this.activate(record); document.getElementById('title').focus(); document.getElementById('title').select();
  }
  activate(record) {
    clearTimeout(this.timer); this.conflict = false; this.current = record; this.host.apply(record.recipe); this.host.clearJob();
    this.saved = this.host.snapshot(); this.dirty = false; this.reference(); this.mode(); this.status('Salvo no servidor','saved'); this.enterEdit();
  }
  async duplicate() {
    this.checkSwitch(); if (this.saving) await this.saving;
    clearTimeout(this.timer);
    const recipe = JSON.parse(this.host.snapshot()); recipe.title = `${recipe.title.slice(0,65)} (cópia)`;
    const record = await this.host.api('/episodes',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({recipe})});
    this.activate(record);
  }
  async list() {
    document.getElementById('episodes-error').textContent = '';
    const records = await this.host.api('/episodes'), root = document.getElementById('episode-records'); root.replaceChildren();
    document.getElementById('home-total').textContent = records.length;
    document.getElementById('home-audio').textContent = records.filter(record=>record.output!=='video').length;
    document.getElementById('home-video').textContent = records.filter(record=>record.output==='video').length;
    if (!records.length) { const empty = this.host.element('div',undefined,'home-empty'); empty.append(this.host.element('strong','Seu próximo episódio começa aqui.'),this.host.element('p','Clique em Novo episódio, escolha áudio ou vídeo e adicione suas gravações.')); root.append(empty); }
    for (const record of records.sort((a,b)=>b.updated_at-a.updated_at)) {
      const row = this.host.element('article',undefined,'episode-record');
      const seed = [...record.id].reduce((sum,char)=>sum+char.charCodeAt(0),0);
      row.style.setProperty('--cover-hue',String((seed * 37) % 360)); row.dataset.title = record.title.toLocaleLowerCase('pt-BR'); row.dataset.type=record.output; row.dataset.updated=record.updated_at;
      const info = this.host.element('div'); info.append(this.host.element('strong',record.title),this.host.element('small',`${record.output === 'video' ? 'Vídeo' : 'Áudio'} · ${record.clips} trechos · ${new Date(record.updated_at*1000).toLocaleString('pt-BR')}`));
      const open = this.host.element('button',undefined,'episode-open'); open.type='button'; open.setAttribute('aria-label',`Abrir episódio: ${record.title}`); open.onclick=()=>this.run(async()=>{
        this.checkSwitch();
        // Explicitly reopening the current record resolves a conflict after user confirmation.
        if (this.conflict && this.current?.id === record.id) { if (!window.confirm('Reabrir a versão salva descartará as alterações locais deste episódio. Continuar?')) return; }
        else await this.prepare();
        const saved = await this.host.api(`/episodes/${record.id}`); this.activate(saved);
      });
      const remove = this.host.element('button','Excluir','danger'); remove.type='button'; remove.onclick=()=>{ menu.open=false; this.deleting=record; document.getElementById('delete-episode-name').textContent=record.title; this.confirm.showModal(); };
      const cover = this.host.element('div',undefined,'episode-cover'); cover.setAttribute('aria-hidden','true');
      const wave = document.createElementNS('http://www.w3.org/2000/svg','svg'); wave.setAttribute('viewBox','0 0 400 180');
      for (let i=0;i<45;i++) {
        const height=12+Math.abs(Math.sin(i*.61+seed)*Math.cos(i*.17))*112;
        const line=document.createElementNS(wave.namespaceURI,'path');
        line.setAttribute('d',`M${24+i*8} ${90-height/2}v${height}`); wave.append(line);
      }
      cover.append(wave,this.host.element('span',record.output==='video'?'FILME & VOZ':'SESSÃO SONORA','cover-caption'));
      const badge=this.host.element('span',record.output==='video'?'Vídeo':'Áudio','episode-badge');
      info.className='episode-card-copy';
      info.replaceChildren(badge,this.host.element('h3',record.title),this.host.element('small',`${record.clips} ${record.clips===1?'trecho':'trechos'} · ${new Date(record.updated_at*1000).toLocaleDateString('pt-BR',{day:'2-digit',month:'short',year:'numeric'})}`));
      const cue=this.host.element('span','Continuar edição ↗','episode-cue');
      open.append(cover,info,cue);
      const menu=this.host.element('details',undefined,'episode-card-menu');
      const summary=this.host.element('summary','•••'); summary.setAttribute('aria-label',`Ações do episódio: ${record.title}`);
      const rename=this.host.element('button','Renomear');rename.type='button';rename.onclick=()=>{menu.open=false;this.run(async()=>{
        this.checkSwitch();if(this.current?.id===record.id)await this.prepare();
        const original=await this.host.api(`/episodes/${record.id}`);
        const title=await window.StudioDialog.name('Renomear episódio',original.recipe.title);if(title===null)return;
        const updated=await this.host.api(`/episodes/${record.id}`,{method:'PUT',headers:{'Content-Type':'application/json'},body:JSON.stringify({version:original.version,recipe:{...original.recipe,title}})});
        if(this.current?.id===record.id){this.current=updated;this.host.apply(updated.recipe);this.saved=this.host.snapshot();this.dirty=false;this.reference();this.mode();}
        await this.list();
      });};
      const duplicate=this.host.element('button','Duplicar');duplicate.type='button';duplicate.onclick=()=>{menu.open=false;this.run(async()=>{
        this.checkSwitch();if(this.current?.id===record.id)await this.prepare();
        const original=await this.host.api(`/episodes/${record.id}`);
        const title=await window.StudioDialog.name('Duplicar episódio',`${original.recipe.title.slice(0,150)} (cópia)`);if(title===null)return;
        await this.host.api('/episodes',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({recipe:{...original.recipe,title}})});
        await this.list();
      });};
      menu.append(summary,rename,duplicate,remove);
      menu.addEventListener('toggle',()=>{if(menu.open)root.querySelectorAll('.episode-card-menu').forEach(other=>{if(other!==menu)other.open=false;});});
      row.append(open,menu); root.append(row);
    }
    this.sort();
  }
  sort() {
    const root=document.getElementById('episode-records'), byTitle=document.getElementById('episode-sort').value==='title';
    [...root.querySelectorAll('.episode-record')].sort((a,b)=>byTitle?a.dataset.title.localeCompare(b.dataset.title,'pt-BR'):Number(b.dataset.updated)-Number(a.dataset.updated)).forEach(row=>root.append(row));
    this.filter();
  }
  filter() {
    const term=document.getElementById('episode-search').value.toLocaleLowerCase('pt-BR');
    const rows=[...document.querySelectorAll('.episode-record')]; rows.forEach(row=>row.hidden=!row.dataset.title.includes(term)||(document.getElementById('episode-type-filter').value!=='all'&&row.dataset.type!==document.getElementById('episode-type-filter').value));
    document.getElementById('episode-search-empty').hidden=!rows.length || rows.some(row=>!row.hidden);
  }
  async remove() {
    this.checkSwitch(); if (this.saving) await this.saving;
    const record=this.deleting; if (this.current?.id===record.id) clearTimeout(this.timer);
    if (this.current?.id===record.id && this.current.version!==record.version) { this.confirm.close(); await this.list(); throw new Error('A lista estava desatualizada. Selecione novamente o episódio para excluir.'); }
    await this.host.api(`/episodes/${record.id}`,{method:'DELETE',headers:{'Content-Type':'application/json'},body:JSON.stringify({version:record.version})});
    this.confirm.close();
    if (this.current?.id===record.id) {
      this.current=null; this.saved=undefined; this.dirty=false; this.host.apply({asset_ids:[],title:'Novo episódio',output:'audio',target_lufs:-16,true_peak:-1.5,channels:1,fade_ms:5,clips:[]}); this.host.clearJob(); this.reference(); this.mode(); this.status('Novo rascunho · ainda não salvo');
    }
    await this.list();
  }
}
