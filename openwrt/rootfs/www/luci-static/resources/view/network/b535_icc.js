'use strict';
'require view';
'require fs';
'require poll';
function readStatus() {
 return fs.exec('/usr/libexec/b535-icc-status', []).then(function(r) {
  if (r.code !== 0) throw new Error(r.stderr || 'Ошибка чтения ICC');
  return JSON.parse(r.stdout);
 });
}
return view.extend({
 load: readStatus,
 render: function(initial) {
  var fields = {};
  function row(key, title) {
   fields[key] = E('td', {class:'td'}, '—');
   return E('tr', {class:'tr'}, [E('td', {class:'td'}, title), fields[key]]);
  }
  var rows = [row('transport','Связь с модемом (ICC)'), row('reply','Ответ модема'), row('sim','SIM-карта'), row('eps','Регистрация EPS (LTE)'), row('regcode','Код регистрации модема'), row('mode','Режим модема (RAT / подрежим)'), row('signal','Сигнал CSQ'), row('pdp','Мобильная сессия (PDP)'), row('error','Ошибка транспорта'), row('uptime','Время работы роутера, с')];
  var raw = E('pre', {style:'white-space:pre-wrap'});
  rows.push(row('software','Программная среда модема (VOS/RTC)'));
  rows.push(row('rnic','Сетевой интерфейс LTE'));
  rows.push(row('address','Ответ с адресами CID1'));
  function update(s) {
   fields.transport.textContent = /(?:^| )active=1(?: |$)/.test(s.icc || '') ? 'ICC активен' : 'ICC не активен';
   fields.reply.textContent = s.sysmode_valid === 'Y' ? 'Получен корректный ответ на запрос режима' : 'Запрос ещё не подтверждён';
   var sim = /(?:^| )present=(-?\d+)/.exec(s.sim_reg || '');
   fields.sim.textContent = sim && sim[1] === '1' ? 'Обнаружена' : sim && sim[1] === '0' ? 'Не обнаружена' : 'Статус пока не получен';
   fields.eps.textContent = s.eps_valid === 'Y' ? (s.eps_registered === 'Y' ? 'Зарегистрирован' : 'Не зарегистрирован') : 'Нет подтверждённого ответа';
   fields.regcode.textContent = s.eps_valid === 'Y' ? s.ps_reg_state : '—';
   fields.mode.textContent = s.sysmode_valid === 'Y' ? s.rat + ' / ' + s.submode : '—';
   var csq = /(?:^| )csq=(\d+)/.exec(s.radio || '');
   fields.signal.textContent = csq ? csq[1] + ' (исходное значение модема)' : 'Нет данных';
   var active = /(?:^| )active=(\d+)/.exec(s.states || '');
   fields.pdp.textContent = active ? 'Активных контекстов: ' + active[1] : 'Статус пока не получен';
   fields.error.textContent = s.transport_error === '0' ? 'Нет ошибок' : s.transport_error || 'Нет данных';
   fields.uptime.textContent = s.uptime || '—';
   fields.software.textContent = /(?:^| )core=1(?: |$)/.test(s.vos || '') && /(?:^| )fault=0(?: |$)/.test(s.vos || '') ? 'VOS и RTC запущены' : 'Не запущена или ошибка';
   fields.rnic.textContent = /(?:^| )registered=1(?: |$)/.test(s.rnic || '') ? 'rmnet0 зарегистрирован; передача данных отключена' : 'Не зарегистрирован';
   fields.address.textContent = s.cid1_valid === 'Y' ? 'Получен корректный ответ' : 'Пока не подтверждён';
   raw.textContent = (s.icc || 'ICC отсутствует') + '\n' + (s.states || '') + '\n' + (s.radio || '') + '\n' + (s.vos || '') + '\n' + (s.rnic || '');
  }
  update(initial);
  poll.add(function() { return readStatus().then(update).catch(function() { fields.transport.textContent = 'Ошибка чтения статуса'; }); }, 5);
  return E('div', {class:'cbi-map'}, [E('h2', {}, 'Мобильная сеть'), E('div', {class:'cbi-section'}, [E('table', {class:'table'}, rows)]), E('p', {class:'cbi-section-descr'}, 'ICC показывает связь с модемом. Регистрация и PDP отображают последние ответы модема в текущей загрузке; доступ в интернет отдельно не проверен.'), E('details', {}, [E('summary', {}, 'Диагностика'), raw])]);
 },
 handleSaveApply:null, handleSave:null, handleReset:null
});
