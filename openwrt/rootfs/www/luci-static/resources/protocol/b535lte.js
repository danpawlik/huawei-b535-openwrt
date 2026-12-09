'use strict';
'require form';
'require network';

return network.registerProtocol('b535lte', {
 getI18n: function() { return _('Встроенный LTE-модем B535'); },
 getIfname: function() { return 'wwan-test0'; },
 getPackageName: function() { return null; },
 isFloating: function() { return true; },
 isVirtual: function() { return true; },
 getDevices: function() { return null; },
 containsDevice: function(ifname) { return network.getIfnameOf(ifname) === this.getIfname(); },
 renderFormOptions: function(s) {
  var o = s.taboption('advanced', form.Value, 'metric', _('Метрика маршрута'));
  o.datatype = 'uinteger'; o.placeholder = '50';
  o = s.taboption('advanced', form.DynamicList, 'dns', _('DNS-серверы'));
  o.datatype = 'ipaddr';
 }
});
