 'use strict';
'require view';
'require fs';
'require ui';
'require poll';
function status() {
 return fs.exec('/usr/libexec/b535-radio-status', []).then(function(r) {
  if (r.code !== 0) throw new Error(r.stderr || 'Не удалось прочитать статус Wi-Fi');
  return JSON.parse(r.stdout);
 });
}
return view.extend({
 load: status,
 render: function(data) {
  var nodes = {}, current = {}, busy = false;
  var table = E('table', {class:'table cbi-section-table'}, [E('tr', {class:'tr table-titles'}, [
   E('th', {class:'th'}, 'Радио'), E('th', {class:'th'}, 'SSID'),
   E('th', {class:'th'}, 'Режим'), E('th', {class:'th'}, 'Сеть'),
   E('th', {class:'th'}, 'Шифрование'), E('th', {class:'th'}, 'Канал'), E('th', {class:'th'}, 'Клиенты'),
   E('th', {class:'th'}, 'Состояние'), E('th', {class:'th cbi-section-actions'}, '')
  ])]);
  function edit(iface) {
   var r = current[iface];
   var ssid = E('input', {class:'cbi-input-text', type:'text', value:r.configured_ssid || r.ssid, autocomplete:'off'});
   var pass = E('input', {class:'cbi-input-password', type:'password', placeholder:'Без изменения', autocomplete:'new-password'});
   var channels = r.interface === 'wlan0' ? [1,2,3,4,5,6,7,8,9,10,11] : [36,40,44,48];
   var channel = E('select', {class:'cbi-input-select'}, channels.map(function(c) { return E('option', {value:String(c)}, 'Канал '+c); }));
   channel.value = String(r.channel);
   var encryption = E('select', {class:'cbi-input-select'}, [E('option', {value:'psk2'}, 'WPA2-PSK (CCMP)'), E('option', {value:'psk-mixed'}, 'WPA/WPA2-PSK (CCMP)')]);
   encryption.value = r.encryption || 'psk2';
   var message = E('p', {'aria-live':'polite'});
   function row(label, input, help) {
    return E('div', {class:'cbi-value'}, [E('label', {class:'cbi-value-title'}, label), E('div', {class:'cbi-value-field'}, [input, help ? E('div', {class:'cbi-value-description'}, help) : E([])])]);
   }
   var apply = E('button', {class:'btn cbi-button cbi-button-apply', type:'button', click:function() {
    if (busy) return;
    var size = new TextEncoder().encode(ssid.value).length;
    if (size < 1 || size > 32 || /[\x00-\x1f\x7f]/.test(ssid.value)) {
     message.textContent = 'SSID: 1–32 байта UTF-8 без управляющих символов.'; return;
    }
    if (pass.value && !/^[\x20-\x7e]{8,63}$/.test(pass.value)) {
     message.textContent = 'Пароль WPA: 8–63 символа ASCII.'; return;
    }
    busy = true; apply.disabled = true;
    message.textContent = 'Применение… Устройства выбранной сети переподключатся.';
    return fs.exec('/usr/libexec/b535-radio-apply', [iface, ssid.value, pass.value, channel.value, encryption.value]).then(function(result) {
     if (result.code !== 0) throw new Error(result.stderr || result.stdout || 'Ошибка применения');
     return status().then(function(next) { update(next); ui.hideModal(); ui.addNotification(null, E('p', {}, 'Настройки Wi-Fi сохранены в NAND и применены.'), 'info'); });
    }).catch(function(error) { message.textContent = String(error); })
      .finally(function() { busy = false; apply.disabled = false; });
   }}, 'Сохранить и применить');
   ui.showModal('Беспроводная сеть: ' + r.band, [
    E('div', {class:'cbi-map'}, [
     E('h3', {}, 'Настройка интерфейса'), row('ESSID', ssid),
     row('Шифрование', encryption),
     row('Ключ', pass, 'Оставьте поле пустым, чтобы сохранить действующий пароль.'),
     row('Канал', channel, '2,4 ГГц: 1–11; 5 ГГц: 36/40/44/48.'), message
    ]),
    E('div', {class:'right'}, [E('button', {class:'btn', click:function() { if (!busy) ui.hideModal(); }}, 'Отмена'), ' ', apply])
   ]);
  }
  (data.radios || []).forEach(function(r) {
   var name = E('strong'), ssid = E('span'), clients = E('span'), state = E('span', {class:'label success'});
   nodes[r.interface] = {name:name, ssid:ssid, clients:clients, state:state};
   table.appendChild(E('tr', {class:'tr cbi-section-table-row cbi-section-node'}, [
    E('td', {class:'td'}, [name, E('br'), E('small', {}, r.band + ' · ' + r.interface)]),
    E('td', {class:'td'}, [ssid]), E('td', {class:'td'}, 'Точка доступа'),
    E('td', {class:'td'}, 'br-wifi'), E('td', {class:'td'}, r.encryption === 'psk2' ? 'WPA2-PSK / CCMP' : 'WPA/WPA2-PSK / CCMP'),
    E('td', {class:'td'}, String(r.channel)), E('td', {class:'td'}, [clients]), E('td', {class:'td'}, [state]),
    E('td', {class:'td cbi-section-actions'}, [E('button', {class:'btn cbi-button cbi-button-edit', click:function() { edit(r.interface); }}, 'Изменить')])
   ]));
  });
  function update(next) {
   (next.radios || []).forEach(function(r) {
    current[r.interface] = r;
    if (nodes[r.interface]) { nodes[r.interface].name.textContent = r.band || r.interface; nodes[r.interface].ssid.textContent = r.ssid || r.interface; nodes[r.interface].clients.textContent = String(r.clients || 0); nodes[r.interface].state.textContent = r.state === 'ENABLED' ? 'Включено' : r.state; }
   });
  }
  update(data);
  poll.add(function() { return status().then(update).catch(function() { Object.keys(nodes).forEach(function(k) { nodes[k].state.textContent = 'Недоступно'; }); }); }, 5);
  return E('div', {class:'cbi-map'}, [E('h2', {}, 'Беспроводная сеть'),
   E('div', {class:'cbi-map-descr'}, 'Обзор сетей Wi-Fi и настройка доступа.'),
   E('div', {class:'cbi-section'}, [table]),
   E('p', {class:'cbi-section-descr'}, 'Доступны каналы, SSID и WPA-режим. Ширина канала и сканирование зависят от закрытого драйвера Huawei.')
  ]);
 },
 handleSaveApply:null, handleSave:null, handleReset:null
});
