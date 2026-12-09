'use strict';
'require view';
'require rpc';
'require ui';
var callStatus=rpc.declare({object:'huawei',method:'status',expect:{'':{}}});
var callInterfaces=rpc.declare({object:'network.interface',method:'dump',expect:{interface:[]},reject:true});
var callData=rpc.declare({object:'huawei',method:'set_mobile_data',params:['enabled'],expect:{'':{}}});
var callSet=rpc.declare({object:'huawei',method:'set_lte',params:['mode','mask'],expect:{'':{}}});
var callAPN=rpc.declare({object:'huawei',method:'auto_apn',expect:{'':{}}});
function row(label,value){return E('tr',{},[E('td',{'style':'width:35%'},label),E('td',{},value==null||value===''?'—':String(value))]);}
function table(rows){return E('table',{'class':'table'},rows);}
return view.extend({
 load:function(){
  return Promise.all([callStatus(),callInterfaces().catch(function(){return null;})]);
 },
 render:function(results){
  var s=results[0],interfaces=results[1];
  var lte=Array.isArray(interfaces)&&interfaces.find(function(iface){return iface.interface==='lte';});
  var addresses=lte?['ipv4-address','ipv6-address'].reduce(function(list,key){
   return list.concat((lte[key]||[]).map(function(entry){return entry.address;}));
  },[]).filter(Boolean):[];
  var linkStatus=!Array.isArray(interfaces)?'Статус недоступен':!lte?'Интерфейс отсутствует':
   lte.pending?'Подключается':lte.up?'Поднят':'Не поднят';
  var errors=lte?(lte.errors||[]).map(function(error){return error.code;}).filter(Boolean):[];
  var addressStatus=lte?(addresses.join(', ')||'IP-адрес не назначен'):null;
  var monitoring=s.monitoring||{},network=s.network||{},signal=s.signal||{},mode=s.mode||{};
  var dataOn=(s.data||{}).dataswitch==='1',dataFeedback=E('p',{});
  var dataButton=E('button',{'class':'btn cbi-button-action'},dataOn?'Выключить мобильные данные':'Включить мобильные данные');
  dataButton.disabled=!s.controlReady;
  dataButton.addEventListener('click',async function(){dataButton.disabled=true;try{var v=await callData(dataOn?'0':'1');if(!v.ok)throw new Error(v.error||'Ошибка сохранения');dataOn=v.enabled==='1';dataButton.textContent=dataOn?'Выключить мобильные данные':'Включить мобильные данные';dataFeedback.textContent='Настройка сохранена и проверена.';}catch(e){dataFeedback.textContent=e.message;}finally{dataButton.disabled=!s.controlReady;}});
  var sim=({'255':'Не обнаружена','256':'Ошибка SIM','257':'Готова','260':'Требуется PIN','261':'Требуется PUK'})[(s.pin||{}).SimState]||(monitoring.SimStatus==='1'?'Готова':monitoring.SimStatus);

  var modeSelect=E('select',{'class':'cbi-input-select'},[E('option',{value:'00'},'Автоматический выбор сети'),E('option',{value:'03'},'Только LTE')]);modeSelect.value=mode.NetworkMode||'00';
  var all=mode.LTEBand&&s.supportedMask&&BigInt('0x'+mode.LTEBand)===BigInt('0x'+s.supportedMask);
  var auto=E('input',{type:'checkbox'});auto.checked=!!all;
  var boxes=[];var bandPanel=E('div',{'style':'display:flex;gap:18px;flex-wrap:wrap;margin:15px 0'},(s.supportedBands||[]).map(function(b){
   var input=E('input',{type:'checkbox'});input.checked=!!mode.LTEBand&&!!(BigInt('0x'+mode.LTEBand)&(1n<<BigInt(b-1)));input.disabled=auto.checked;boxes.push({band:b,input:input});
   return E('label',{},[input,' B'+b]);
  }));auto.addEventListener('change',function(){boxes.forEach(function(x){x.input.disabled=auto.checked;});});
  var feedback=E('p',{},'');
  var apnFeedback=E('p',{},'');
  var apnButton=E('button',{'class':'btn cbi-button-action'},'Включить авто-APN');apnButton.disabled=!s.controlReady;
  apnButton.addEventListener('click',async function(){apnButton.disabled=true;try{var a=await callAPN();if(!a.ok)throw new Error(a.error||'Не удалось применить APN');apnFeedback.textContent='Авто-APN включён и проверен. Профиль: '+a.profile;}catch(e){apnFeedback.textContent=e.message;}finally{apnButton.disabled=false;}});

  var button=E('button',{'class':'btn cbi-button-action'},'Применить диапазоны');button.disabled=!s.controlReady;
  button.addEventListener('click',async function(){
   var mask='auto';if(!auto.checked){var bits=0n;boxes.forEach(function(x){if(x.input.checked)bits|=1n<<BigInt(x.band-1);});if(!bits){ui.addNotification(null,E('p',{},'Выберите хотя бы один диапазон.'),'error');return;}mask=bits.toString(16);}
   button.disabled=true;feedback.textContent='Применяю…';
   try{var r=await callSet(modeSelect.value,mask);if(!r.ok)throw new Error(r.error||'Модем отклонил настройку');feedback.textContent='Настройки применены и проверены по ответу модема.';}catch(e){feedback.textContent=e.message;ui.addNotification(null,E('p',{},e.message),'error');}finally{button.disabled=false;}
  });
  return E('div',{},[
   E('h2',{},'LTE'),E('p',{},'Состояние модема и выбор диапазонов.'),
   s.error?E('div',{'class':'alert-message error'},s.error):E('span'),
   E('div',{'class':'cbi-section'},[E('h3',{},'LTE'),table([row('SIM',sim),row('Оператор',network.FullName),row('Сессия LTE модема',({'900':'Подключается','901':'Подключено','902':'Отключено','903':'Отключается'})[monitoring.ConnectionStatus]||monitoring.ConnectionStatus),row('Текущий диапазон',signal.band),row('RSRP',signal.rsrp),row('RSRQ',signal.rsrq),row('SINR',signal.sinr),row('Обновлено',s.time)]),E('p',{'class':'cbi-help'},'Статус «Подключено» сообщает о состоянии сессии модема. Он сам по себе не проверяет доступ в Интернет.')]),
   E('div',{'class':'cbi-section'},[E('h3',{},'Интерфейс LTE в OpenWrt'),table([row('Состояние',linkStatus),row('IP-адрес',addressStatus),row('Ошибки',errors.join(', '))])]),
   E('div',{'class':'cbi-section'},[E('h3',{},'Мобильные данные'),dataButton,dataFeedback]),
   E('div',{'class':'cbi-section'},[E('h3',{},'Диапазоны LTE'),s.controlError?E('p',{'class':'alert-message error'},s.controlError):E('span'),modeSelect,E('p',{},[E('label',{},[auto,' Авто: все поддерживаемые диапазоны'])]),bandPanel,E('p',{},'Смена диапазонов может временно прервать LTE-соединение.'),button,feedback]),
   E('div',{'class':'cbi-section'},[E('h3',{},'Авто-APN'),E('p',{},'Автоматический выбор точки доступа штатным модемом по SIM-карте. Корпоративные APN настраиваются отдельно. Смена профиля может временно прервать LTE.'),apnButton,apnFeedback]),
   E('button',{'class':'btn','click':()=>window.location.reload()},'Обновить состояние')
  ]);
 },handleSaveApply:null,handleSave:null,handleReset:null
});
