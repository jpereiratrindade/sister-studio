/* Local presentation only: filter and sort loaded records without rewriting data. */
(() => {
  const normalize = value => value.normalize('NFD').replace(/[\u0300-\u036f]/g, '').toLocaleLowerCase('pt-BR');
  for (const toolbar of document.querySelectorAll('[data-record-tools]')) {
    const root = document.getElementById(toolbar.dataset.recordTools);
    if (!root) continue;
    const query = toolbar.querySelector('input[type="search"]');
    const order = toolbar.querySelector('select');
    const message = document.createElement('p');
    message.className = 'record-status'; message.setAttribute('role', 'status');
    root.after(message);
    function update() {
      const rows = [...root.children].filter(row => row.matches('.file-row,.history-item,.record-card,.transcription-record'));
      const term = normalize(query.value.trim());
      const sorted = [...rows].sort((a,b) => order.value === 'title' ?
        (a.dataset.recordTitle || a.textContent).localeCompare(b.dataset.recordTitle || b.textContent, 'pt-BR') :
        Number(b.dataset.recordTime || 0) - Number(a.dataset.recordTime || 0));
      if (sorted.some((row, index) => row !== rows[index])) sorted.forEach(row => root.append(row));
      rows.forEach(row => { row.hidden = !normalize(row.dataset.recordSearch || row.textContent).includes(term); });
      const count = rows.filter(row => !row.hidden).length;
      message.textContent = rows.length ? `${count} de ${rows.length} registros${count ? '' : ' · Nenhum resultado para esta busca.'}` : '';
    }
    query.addEventListener('input', update); order.addEventListener('change', update);
    new MutationObserver(update).observe(root, {childList:true}); update();
  }
})();

window.StudioDialog = {
  async name(title, value = '') { return this.open(title, 'Escolha um nome que facilite encontrar esta produção.', value); },
  async message(title, text) { return this.open(title, text); },
  open(title, text, value) {
    return new Promise(resolve => {
      const dialog=document.createElement('dialog');dialog.className='studio-dialog';dialog.setAttribute('aria-label',title);
      const form=document.createElement('form');form.method='dialog';
      const heading=document.createElement('h2');heading.textContent=title;
      const copy=document.createElement('p');copy.textContent=text;
      form.append(heading,copy);
      let input;
      if(value!==undefined){const label=document.createElement('label');label.textContent='Nome do registro';input=document.createElement('input');input.value=value;input.required=true;input.maxLength=160;label.append(input);form.append(label);}
      const actions=document.createElement('div');actions.className='section-actions';
      const cancel=document.createElement('button');cancel.type='button';cancel.className='studio-button';cancel.textContent=value===undefined?'Fechar':'Cancelar';cancel.onclick=()=>dialog.close();
      actions.append(cancel);
      if(input){const save=document.createElement('button');save.type='submit';save.className='studio-button is-primary';save.textContent='Salvar';actions.append(save);form.onsubmit=event=>{event.preventDefault();if(input.value.trim()){dialog.returnValue=input.value.trim();dialog.close();}else{input.setCustomValidity('Informe um nome.');input.reportValidity();}};input.oninput=()=>input.setCustomValidity('');}
      form.append(actions);dialog.append(form);document.body.append(dialog);
      dialog.addEventListener('close',()=>{const result=dialog.returnValue;dialog.remove();resolve(result||null);},{once:true});
      dialog.showModal();if(input){input.focus();input.select();}
    });
  }
};
