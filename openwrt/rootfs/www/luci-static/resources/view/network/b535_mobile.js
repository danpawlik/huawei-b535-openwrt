'use strict';
'require view';
'require fs';
'require ui';
'require uci';
'require poll';
'require dom';

/* B535 "Мобильная сеть": signal, connection, APN, bands, tower search / lock. */

var BANDS = [
	{ b: 1,  f: '2100', d: 'FDD' }, { b: 3,  f: '1800', d: 'FDD' },
	{ b: 7,  f: '2600', d: 'FDD' }, { b: 8,  f: '900',  d: 'FDD' },
	{ b: 20, f: '800',  d: 'FDD' }, { b: 28, f: '700',  d: 'FDD' },
	{ b: 32, f: '1500', d: 'SDL' }, { b: 38, f: '2600', d: 'TDD' }
];
var APN_PRESETS = [
	{ n: 'МТС',          apn: 'internet.mts.ru',    u: 'mts',     p: 'mts' },
	{ n: 'МегаФон',      apn: 'internet',           u: 'gdata',   p: 'gdata' },
	{ n: 'Билайн',       apn: 'internet.beeline.ru', u: 'beeline', p: 'beeline' },
	{ n: 'T2 (Tele2)',   apn: 'internet.tele2.ru',  u: '',        p: '' },
	{ n: 'Yota',         apn: 'internet.yota',      u: '',        p: '' },
	{ n: 'Т-Мобайл',     apn: 'm.tinkoff',          u: '',        p: '' }
];
/* B1|B3|B7|B8|B20|B28|B32|B38 — fallback if bands get fails */
var ALL_MASK = '00000020880800c5';
var SIGNAL_HISTORY_MS = 180000;

var OP_COLORS = {
	'мтс': '#e30611', 'mts': '#e30611',
	'мегафон': '#00b956', 'megafon': '#00b956',
	'билайн': '#ffe500', 'beeline': '#ffe500',
	't2': '#000000', 'tele2': '#000000', 'т2': '#000000',
	'yota': '#00a0e3', 'йота': '#00a0e3',
	'т-мобайл': '#ffdd2d', 'tinkoff': '#ffdd2d'
};

/* metric scales: [min, max, thresholds poor/fair/good/excellent] */
var METRICS = {
	rsrp: { name: 'RSRP', unit: 'dBm', min: -130, max: -60, t: [-110, -100, -90, -80],
		help: 'Мощность сигнала вышки. Главный показатель «сколько палок».' },
	sinr: { name: 'SINR', unit: 'dB', min: -5, max: 30, t: [0, 5, 13, 20],
		help: 'Чистота сигнала (сигнал/шум). От него больше всего зависит скорость.' },
	rsrq: { name: 'RSRQ', unit: 'dB', min: -20, max: -3, t: [-17, -13, -10, -7],
		help: 'Качество сигнала с учётом загруженности и помех.' },
	rssi: { name: 'RSSI', unit: 'dBm', min: -110, max: -40, t: [-95, -85, -75, -65],
		help: 'Общая мощность на входе, включая помехи. Справочно.' }
};
var LEVELS = [
	{ name: 'Нет сигнала', color: '#9aa0a6' },
	{ name: 'Плохо',       color: '#d64545' },
	{ name: 'Слабо',       color: '#e07b24' },
	{ name: 'Средне',      color: '#d4a017' },
	{ name: 'Хорошо',      color: '#5aa83c' },
	{ name: 'Отлично',     color: '#2e9e5b' }
];

var CSS = '\
.b5m,.b5m-tower-dialog{--b5m-card:rgba(127,127,127,.07);--b5m-line:rgba(127,127,127,.24);--b5m-mute:rgba(127,127,127,.95);\
--b5m-accent:var(--b535-accent,#2e7dd7);--b5m-soft:rgba(46,125,215,.1)}\
.b5m h2{margin:0 0 8px}\
.b5m-ico{flex:none;width:18px;height:18px;fill:none;stroke:currentColor;stroke-width:2;stroke-linecap:round;stroke-linejoin:round}\
.b5m-card h3>.b5m-ico{color:var(--b5m-accent)}\
.b5m .cbi-button .b5m-ico{width:16px;height:16px}\
.b5m{container-type:inline-size;--b5m-gap:8px}\
/* Adjacent panels share intrinsic rows; a narrow screen keeps signal and speed together. */\
.b5m-top,.b5m-bot,.b5m-stack{display:grid;gap:var(--b5m-gap);min-width:0}\
.b5m-top{grid-template-columns:minmax(0,6fr) minmax(0,5fr);grid-template-areas:"signal connection" "speed towers";margin-bottom:var(--b5m-gap)}\
.b5m-top>.b5m-signal{grid-area:signal}.b5m-top>.b5m-speed{grid-area:speed}.b5m-top>.b5m-connection{grid-area:connection}.b5m-top>#b535-tower-search{grid-area:towers}\
.b5m-bot{grid-template-columns:repeat(3,minmax(0,1fr))}.b5m-stack{grid-template-rows:1fr auto}\
@container(min-width:641px) and (max-width:950px){.b5m-top{grid-template-columns:minmax(0,.95fr) minmax(0,1.05fr)}}\
@container(max-width:850px){.b5m-bot{grid-template-columns:repeat(2,minmax(0,1fr))}.b5m-bot>.b5m-guard{grid-column:1/-1}}\
@container(max-width:640px){.b5m-top,.b5m-bot{grid-template-columns:minmax(0,1fr)}.b5m-top{grid-template-areas:"signal" "speed" "connection" "towers"}}\
.b5m-card{display:flex;flex-direction:column;background:var(--b5m-card);border:1px solid var(--b5m-line);border-radius:10px;padding:9px 11px;min-width:0;line-height:1.35}\
.b5m-card-head{display:flex;align-items:center;gap:6px;margin:0 0 5px}\
.b5m-card .b5m-card-head h3{display:flex;align-items:center;flex:1;min-width:0;gap:7px;margin:0;font-size:1em;line-height:1.25;border:0;padding:0;background:none}\
.b5m-card .b5m-i{flex:none;display:inline-grid;place-items:center;width:24px;height:24px;box-sizing:border-box;margin:0;padding:0;border:0;background:transparent;color:var(--b535-muted,var(--b5m-mute));cursor:pointer}\
.b5m-i span{display:grid;place-items:center;width:16px;height:16px;box-sizing:border-box;border:1.5px solid currentColor;border-radius:50%;font:italic 700 11px/1 Georgia,serif}\
.b5m-i[aria-expanded=true],.b5m-i:hover{color:var(--b5m-accent)}\
.b5m-help{margin:0 0 6px;padding:5px 8px;border-inline-start:2px solid var(--b5m-accent);font-size:.88em}\
.b5m-sub{color:var(--b535-muted,var(--b5m-mute));font-size:.84em;margin:0 0 5px;line-height:1.3}\
.b5m-actions{padding-top:6px;display:flex;flex-wrap:wrap;align-items:center;gap:5px}\
.b5m .cbi-button,.b5m-tower-dialog .cbi-button{display:inline-flex;align-items:center;justify-content:center;gap:5px;min-height:32px;margin:0;padding:4px 10px;border-radius:7px;font-weight:600;line-height:1.2;letter-spacing:normal;text-shadow:none;white-space:normal}\
.b5m .cbi-button[disabled],.b5m-tower-dialog .cbi-button[disabled]{opacity:.5;cursor:not-allowed}\
.b5m button:focus-visible,.b5m-tower-dialog button:focus-visible,.b5m input:focus-visible,.b5m select:focus-visible,.b5m-tower-dialog select:focus-visible{outline:2px solid var(--b5m-accent);outline-offset:2px}\
.b5m-signal-refresh{display:inline-flex;align-items:center;gap:4px;margin:0;color:var(--b535-muted,var(--b5m-mute));font-size:.84em}\
.b5m .b5m-signal-refresh select{width:auto;min-width:0;margin:0}\
.b5m-signal .b5m-metrics{margin-top:auto}.b5m-top>#b535-tower-search>.b5m-actions{margin-top:auto}.b5m-card-head{container-type:inline-size}.b5m-bot>.b5m-card>.b5m-actions{margin-top:auto}\
.b5m-card.b5m-speed .b5m-speed-grid{margin:0}\
.b5m-card.b5m-speed .b5m-speed-item{padding:4px 7px}\
.b5m-speed-body{--speed-columns:repeat(3,minmax(0,1fr));--speed-gap:6px;position:relative;display:grid;grid-template-columns:var(--speed-columns);column-gap:var(--speed-gap)}.b5m-speed-body[data-error] .b5m-rate{visibility:hidden}\
.b5m-speed-error{position:absolute;grid-area:1/1/2/3;inset:0;overflow:auto;display:grid;align-content:safe center;margin:0;padding:4px 8px;border-inline-start:2px solid var(--b5m-accent)}\
@container(max-width:365px){.b5m-card-head .b5m-label-more{display:none}}\
.b5m-sub:empty{display:none}\
.b5m-speed-grid{grid-area:1/1/2/-1;display:grid;grid-template-columns:var(--speed-columns);gap:var(--speed-gap);margin:7px 0 4px}\
@media(max-width:480px){.b5m-speed-body{--speed-columns:1fr 1fr .82fr;--speed-gap:4px}.b5m-speed-grid .b5m-speed-item{padding:4px 5px}}\
.b5m-speed-item{container-type:inline-size;min-width:0;padding:7px 8px;border:1px solid var(--b535-line,var(--b5m-line));border-radius:8px;background:var(--b535-panel,var(--b5m-card))}\
.b5m-speed-item dt{font-size:.78em;color:var(--b535-muted,var(--b5m-mute));line-height:1.3;white-space:normal}\
.b5m-speed-item dd{margin:2px 0 0;font-size:clamp(18px,17cqi,30px);font-weight:700;line-height:1.15;font-variant-numeric:tabular-nums;white-space:nowrap}\
.b5m-speed-item.b5m-rate dd{font-size:clamp(21px,20cqi,36px);height:1.15em}.b5m-rate .b5m-wide-rate{font-size:min(1em,22cqi)}\
.b5m-speed-item meter{width:100%;height:8px;display:block;margin-top:5px;accent-color:var(--b5m-accent)}\
.b5m-speed-item meter::-webkit-meter-bar{border:0;border-radius:4px;background:var(--b535-tint,var(--b5m-line))}\
.b5m-speed-item meter::-webkit-meter-optimum-value{border-radius:4px;background:var(--b5m-accent)}\
.b5m-speed-item meter::-moz-meter-bar{border-radius:4px;background:var(--b5m-accent)}\
.b5m-speed-scale,.b5m-speed-ttl{display:block;margin-top:2px;color:var(--b535-muted,var(--b5m-mute));font-size:.75em;line-height:1.35;font-variant-numeric:tabular-nums;white-space:nowrap}\
.b5m-speed-scale{text-align:end}.b5m-speed-ttl[hidden]{display:none}\
.b5m .b5m-speed-action{display:inline-grid;place-items:center}.b5m-speed-action>span{grid-area:1/1;white-space:nowrap}\
.b5m-speed-action .b5m-busy-label,.b5m-speed-action[aria-busy] .b5m-start-label{visibility:hidden}.b5m-speed-action[aria-busy] .b5m-busy-label{visibility:visible}\
.b5m-hero{display:grid;grid-template-columns:auto auto minmax(0,1fr);align-items:center;gap:10px;margin-bottom:4px}\
.b5m-bars{display:flex;align-items:flex-end;gap:4px;height:30px}\
.b5m-bars span{width:9px;border-radius:2px;background:var(--b5m-line);transition:background .4s}\
.b5m-level{font-size:1.35em;font-weight:700;line-height:1.1;white-space:nowrap}\
.b5m-levelsub{color:var(--b5m-mute);font-size:.84em;margin-top:2px;white-space:nowrap}\
.b5m-chartbox{min-width:0}\
.b5m-chart{width:100%;height:34px;display:block;border-bottom:1px dashed var(--b5m-line)}\
.b5m-legend{display:flex;justify-content:flex-end;flex-wrap:wrap;gap:4px 12px;font-size:.75em;color:var(--b5m-mute)}\
.b5m-legend i{display:inline-block;width:8px;height:8px;border-radius:2px;margin-right:4px}\
.b5m-metrics{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:4px 18px}\
@media(max-width:480px){.b5m-hero{grid-template-columns:auto minmax(0,1fr) minmax(90px,.95fr);gap:6px}.b5m-bars{gap:3px}.b5m-bars span{width:7px}.b5m-chart{height:30px}.b5m-legend{gap:2px 5px}\
.b5m-levelsub{white-space:normal}.b5m-metrics{column-gap:10px}.b5m-mhead{font-size:.9em}.b5m-metric .b5m-pill{padding-inline:4px}}\
.b5m-metric{display:flex;flex-direction:column;margin:4px 0;cursor:help}\
.b5m-mhead{flex:1;display:flex;align-content:center;flex-wrap:wrap;justify-content:space-between;align-items:center;gap:2px 8px}\
.b5m-mname{font-weight:600}\
.b5m-mval{font-variant-numeric:tabular-nums;font-weight:600;white-space:nowrap}\
.b5m-track{position:relative;height:6px;border-radius:3px;margin:5px 0 2px;\
background:linear-gradient(90deg,#d64545 0%,#e07b24 28%,#d4a017 50%,#5aa83c 72%,#2e9e5b 100%);opacity:.9}\
.b5m-dot{position:absolute;top:50%;width:13px;height:13px;margin:-6.5px 0 0 -6.5px;border-radius:50%;\
background:#fff;border:3px solid var(--b5m-mute);box-shadow:0 1px 3px rgba(0,0,0,.35);transition:left .5s}\
.b5m-tiles{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:4px}\
.b5m-connection{container:b5m-conn / inline-size}\
.b5m-conn-tiles{grid-template-columns:repeat(6,minmax(0,1fr))}.b5m-conn-tiles>.b5m-tile{grid-column:span 2}.b5m-conn-tiles>.hi{grid-column:span 3}\
@container b5m-conn (max-width:275px){.b5m-conn-tiles>.b5m-tile{grid-column:span 3}}\
@container b5m-conn (max-width:345px){.b5m-conn-tiles>.hi{grid-column:span 2}.b5m-conn-tiles>.b5m-numrow{grid-column:span 4}}\
.b5m-tile{border:1px solid var(--b5m-line);border-radius:9px;padding:4px 6px;min-width:0}\
.b5m-tile small{display:block;color:var(--b5m-mute);font-size:.78em;margin-bottom:2px}\
.b5m-tile b{font-size:1.02em;font-variant-numeric:tabular-nums;overflow-wrap:anywhere}\
.b5m-conn-tiles>.b5m-tile{padding:3px 5px}.b5m-conn-tiles>.b5m-tile small{line-height:1.2;margin:0 0 1px}.b5m-conn-tiles>.b5m-tile b{display:block;line-height:1.25}\
.b5m-tile.hi{border-color:rgba(46,125,215,.45);background:rgba(46,125,215,.08)}\
.b5m-opname{font-size:1.15em}\
.b5m-oplmn{display:inline-block;white-space:nowrap;font-size:.78em;font-weight:400;color:var(--b5m-mute);margin-inline-start:5px}\
.b5m-numrow{display:grid;grid-template:"label actions" auto "number actions" auto / minmax(0,1fr) auto;align-content:center;column-gap:4px}\
.b5m-numrow>small{grid-area:label}.b5m-numrow>b{grid-area:number;min-width:0}.b5m-numrow #b5m-sim-number{white-space:nowrap;font-variant-numeric:tabular-nums}\
.b5m-number-actions{grid-area:actions;display:flex;align-items:center;align-self:center;justify-self:end;gap:3px}.b5m-number-actions:empty{display:none}\
@container b5m-conn (max-width:430px){.b5m-numrow{grid-template-areas:"label actions" "number number";row-gap:2px}}\
.b5m-copy{cursor:pointer;border:1px solid var(--b5m-line);background:transparent;border-radius:6px;\
padding:1px 7px;font-size:.78em;line-height:1.4;color:inherit}\
.b5m-numrow .b5m-copy{display:inline-flex;align-items:center;justify-content:center;box-sizing:border-box;min-width:24px;min-height:24px;margin:0;padding:2px}.b5m-numrow .b5m-ico{width:16px;height:16px}\
.b5m-copy:hover{border-color:var(--b5m-accent);color:var(--b5m-accent)}\
.b5m-pill{display:inline-block;padding:1px 8px;border-radius:999px;font-size:.78em;font-weight:600;color:#fff;white-space:nowrap}\
.b5m-chips{display:grid;grid-template-columns:repeat(4,minmax(0,1fr));gap:4px;margin-top:5px}\
@container(max-width:850px){.b5m-chips{gap:3px}.b5m-chip small{line-height:1.15}}\
.b5m .b5m-chip{box-sizing:border-box;min-width:0;margin:0;background:transparent;color:inherit;font:inherit;line-height:1.25;cursor:pointer;user-select:none;border:2px solid var(--b5m-line);border-radius:9px;padding:4px 2px;\
text-align:center;line-height:1.15;font-weight:600;transition:all .15s}\
.b5m-chip small{display:block;font-size:.72em;font-weight:400;color:var(--b5m-mute)}\
.b5m .b5m-chip.on{border-color:var(--b5m-accent);background:rgba(46,125,215,.14)}\
.b5m-chip.cur{box-shadow:0 0 0 2px #2e9e5b inset}\
.b5m-chip.dis{opacity:.5;cursor:default}\
.b5m-presets{display:grid;grid-template-columns:repeat(4,minmax(0,1fr));gap:4px}.b5m .b5m-presets .cbi-button{min-width:0;padding-inline:3px;white-space:nowrap}\
.b5m-check{display:flex;align-items:center;gap:6px;font-weight:600}\
.b5m-form{display:grid;grid-template-columns:1fr 1fr;gap:4px 7px}\
.b5m-form .full{grid-column:1/-1}\
.b5m-field{display:flex;flex-direction:column;gap:2px;min-width:0}\
.b5m-field>span{font-size:.8em;color:var(--b5m-mute)}\
.b5m-field input,.b5m-field select{width:100%!important;min-width:0;box-sizing:border-box}\
.b5m-inline-form{display:grid;gap:3px;margin:3px 0}\
.b5m-inline-row{display:flex;align-items:center;justify-content:space-between;gap:5px 8px;min-width:0;margin:0;font-size:.88em}\
.b5m-inline-row>span:first-child{min-width:0;overflow-wrap:anywhere}\
.b5m-inline-input{display:flex;align-items:center;gap:4px;white-space:nowrap}\
.b5m .b5m-inline-input input{box-sizing:border-box;width:4.5em;min-width:0;margin:0;text-align:center;font-variant-numeric:tabular-nums}\
.b5m-inline-unit,.b5m-form-hint{color:var(--b535-muted,var(--b5m-mute));font-size:.81em}\
.b5m-form-hint{margin:0;line-height:1.3}\
.b5m-ttl-controls{display:flex;flex-wrap:wrap;justify-content:space-between;align-items:center;gap:5px;margin:4px 0}\
.b5m-ttl-controls .cbi-button{margin:0}\
.b5m-inline-row:has(input:disabled){opacity:.55}\
.b5m-bot .b5m-ttl{display:grid;grid-template-columns:minmax(0,1fr) auto auto;align-items:center;column-gap:4px}\
.b5m-ttl .b5m-card-head{display:contents}.b5m-ttl .b5m-card-head h3{grid-column:1;grid-row:1}.b5m-ttl .b5m-card-head .b5m-i{grid-column:3;grid-row:1}\
.b5m-ttl .b5m-ttl-state{grid-column:1;grid-row:2;text-align:start;line-height:1.2}.b5m-ttl .b5m-help{grid-column:1/-1;grid-row:3;margin:4px 0 0}\
.b5m-ttl .b5m-ttl-controls{grid-row:1/3;grid-column:2;justify-self:end}\
@container(min-width:641px) and (max-width:850px){.b5m-guard .b5m-inline-form{grid-template-columns:repeat(3,minmax(0,1fr));column-gap:14px}.b5m-guard .b5m-inline-row{flex-wrap:wrap}}\
.b5m-wd-toggle{position:relative;display:flex;justify-content:space-between;align-items:center;gap:8px;padding:5px 8px;margin:0 0 4px;border:1px solid var(--b5m-line);\
border-radius:9px;font-weight:600;cursor:pointer}\
.b5m-wd-toggle:has(input:checked){border-color:var(--b5m-accent);background:var(--b5m-soft)}\
.b5m-wd-toggle input{position:absolute;width:1px;height:1px;margin:0;clip-path:inset(50%);overflow:hidden}\
.b5m-wd-switch{position:relative;box-sizing:border-box;flex:0 0 40px;height:22px;border:1px solid var(--b535-line,var(--b5m-line));border-radius:12px;background:var(--b5m-line);cursor:pointer}\
.b5m-wd-switch::after{content:"";position:absolute;top:2px;left:2px;width:16px;height:16px;background:#fff;border-radius:50%}\
.b5m-wd-toggle input:checked+.b5m-wd-switch{background:var(--b535-accent,#3050c9)}\
.b5m-wd-toggle input:checked+.b5m-wd-switch::after{left:20px}\
.b5m-wd-toggle input:focus-visible+.b5m-wd-switch{outline:2px solid var(--b535-accent,#3050c9);outline-offset:2px}\
.b5m-wd-toggle input:disabled+.b5m-wd-switch{opacity:.5;cursor:default}\
.b5m-inline-form .b5m-inline-unit{min-width:2em}\
.b5m-setting-state{display:flex;flex-wrap:wrap;justify-content:space-between;align-items:center;gap:2px 8px;padding:5px 8px;margin-bottom:4px;\
border:1px solid var(--b535-line,var(--b5m-line));border-radius:7px;background:var(--b535-subtle,var(--b5m-card));font-size:.84em}\
.b5m-setting-state small{color:var(--b535-muted,var(--b5m-mute));font-size:1em}\
.b5m-wd-status::before{content:"";display:inline-block;width:6px;height:6px;margin:0 5px 1px 0;border-radius:50%;background:var(--b5m-mute)}\
.b5m-wd-status[data-state="ok"]::before{background:#26976a}\
.b5m-wd-status[data-state="nosvc"]::before,.b5m-wd-status[data-state="off"]::before{background:#a46a13}\
.b5m-tower-facts{display:grid;grid-template-columns:minmax(0,1fr) minmax(0,.72fr) minmax(0,1.22fr);gap:0;margin:0;padding:3px 0;font-variant-numeric:tabular-nums}\
.b5m-tower-facts>.b5m-tile{border:0;border-radius:0;padding:0 7px;border-inline-start:1px solid var(--b5m-line)}\
.b5m-tower-facts>.b5m-tile:first-child{padding-inline-start:0;border:0}\
.b5m-tower-facts small{display:flex;align-items:center;gap:3px;line-height:1.2}\
.b5m-tower-facts small .b5m-ico{width:13px;height:13px;color:var(--b535-muted,var(--b5m-mute))}\
.b5m-tower-facts .locked small .b5m-ico{color:var(--b5m-accent)}\
.b5m-tower-facts b{display:block;font-size:.94em}\
#b535-tower-search .b5m-actions{display:grid;grid-template-columns:minmax(0,1.3fr) minmax(0,1fr) minmax(0,.88fr);gap:4px;align-items:stretch}\
#b535-tower-search .cbi-button{width:100%;min-width:0;padding:3px 4px;font-size:.86em;white-space:nowrap;word-break:normal;overflow-wrap:normal}\
@container(max-width:375px){#b535-tower-search .b5m-actions{grid-template-columns:repeat(3,minmax(0,1fr))}#b535-tower-search .b5m-actions .cbi-button{min-height:40px;gap:4px}#b535-tower-search .b5m-caption{font-size:12px}#b535-tower-search .b5m-wide-caption{display:none}#b535-tower-search .b5m-actions .b5m-ico{width:19px;height:19px}}\
@media(pointer:coarse){.b5m #b535-tower-search .b5m-actions .cbi-button{min-height:44px}}\
.b5m .b5m-ttl-controls{justify-content:flex-end;gap:4px;margin:0}.b5m .b5m-ttl-controls input{width:3.5em;min-width:0;box-sizing:border-box;margin:0;text-align:center;font-variant-numeric:tabular-nums}.b5m-ttl .cbi-button{padding-inline:8px}.b5m-ttl-state{color:var(--b535-muted,var(--b5m-mute));font-size:.82em;text-align:end}\
.b5m-note{border-left:4px solid #d4a017;background:rgba(212,160,23,.1);padding:8px 12px;border-radius:6px;margin:0 0 12px;font-size:.9em}\
.b5m-tower-dialog{--b5m-line:var(--b535-line,rgba(127,127,127,.24));--b5m-mute:var(--b535-muted,rgba(127,127,127,.95))}\
.b5m-table{width:100%;min-width:560px;border-collapse:collapse;font-size:.88em;font-variant-numeric:tabular-nums}\
.b5m-table th,.b5m-table td{padding:6px 8px;border-bottom:1px solid var(--b5m-line);text-align:left;vertical-align:middle;white-space:nowrap}\
.b5m-table th{color:var(--b5m-mute);font-weight:600;font-size:.82em;border-bottom-width:2px}\
.b5m-table th:last-child,.b5m-table td:last-child{text-align:right}\
.b5m-table tbody tr:hover{background:rgba(127,127,127,.08)}\
.b5m-table .b5m-sub{white-space:normal}\
.b5m-ranking-scroll{max-height:62vh;overflow:auto}\
.b5m-rank-controls{display:flex;align-items:center;gap:8px;flex-wrap:wrap;margin:5px 0}\
.b5m-rank-controls select{width:auto;min-width:0}\
.b5m-table tr.own{background:rgba(46,158,91,.1)}\
.b5m-table tr.own>td:first-child{box-shadow:inset 3px 0 #2e9e5b}\
.b5m-table tr.foreign{opacity:.6}\
.b5m-place{font-weight:700;text-align:center!important}\
.b5m-place.top{color:#2e9e5b}\
.b5m-vh{position:absolute;width:1px;height:1px;overflow:hidden;clip:rect(0 0 0 0);white-space:nowrap}\
.b5m-opbadge{display:inline-block;padding:2px 8px;border-radius:999px;font-size:.78em;font-weight:700;color:#fff;white-space:nowrap}\
.b5m-opbadge.dark{color:#111}\
.b5m-sig{display:flex;align-items:center;gap:8px;min-width:110px}\
.b5m-sigbar{flex:1;height:6px;border-radius:3px;background:var(--b5m-line);overflow:hidden;min-width:48px}\
.b5m-sigbar i{display:block;height:100%;border-radius:3px}\
.b5m-scanacts{display:flex;flex-wrap:wrap;gap:4px;justify-content:flex-end}\
.b5m-scanacts .cbi-button,.b5m-table .cbi-button{min-height:28px;padding:2px 10px;font-size:.85em}\
#modal_overlay .b5m-tower-dialog .b5m-cell-select{display:inline-flex;align-items:center;justify-content:center;vertical-align:middle;box-sizing:border-box;width:max-content;min-width:0;max-width:none;height:28px;min-height:28px;max-height:28px;margin:0;padding:0 10px;border:1px solid var(--b5m-line);border-radius:6px;background:var(--b535-subtle,var(--b5m-card));color:inherit;font:600 12px/1 system-ui,sans-serif;white-space:nowrap;word-break:normal;writing-mode:horizontal-tb;cursor:pointer}\
#modal_overlay .b5m-cell-select:hover:enabled{border-color:var(--b5m-accent);color:var(--b5m-accent)}\
#modal_overlay .b5m-cell-select:disabled{opacity:.5;cursor:default}\
.b5m-rank-controls[hidden]{display:none!important}\
.b5m-rank-status{font-weight:600;margin:4px 0 10px}\
.b5m-rank-table{min-width:0}\
.b5m-rank-table td small{display:block;margin-top:2px;color:var(--b5m-mute);font-size:12px}\
.b5m-rank-active{background:var(--b535-subtle,rgba(55,130,215,.1))}\
.b5m-rank-active td:first-child{box-shadow:inset 3px 0 var(--b5m-accent)}\
@media(max-width:650px){.b5m-ranking-scroll{max-height:58vh}.b5m-rank-table,.b5m-rank-table tbody{display:block;width:100%}.b5m-rank-table thead{position:absolute;clip-path:inset(50%);width:1px;height:1px;overflow:hidden}.b5m-rank-table tbody tr{display:grid;grid-template-columns:minmax(0,1fr) auto;gap:2px 6px;padding:7px 3px;border-bottom:1px solid var(--b5m-line)}.b5m-rank-table tbody tr td{display:block;padding:2px 4px;border:0;white-space:normal}.b5m-rank-table td[data-label]{grid-column:1/-1;font-size:12px}.b5m-rank-table td[data-label]::before{content:attr(data-label) " · ";color:var(--b5m-mute)}.b5m-rank-table td:last-child{grid-column:2;grid-row:1;align-self:center}.b5m-rank-table td:first-child{grid-column:1;grid-row:1}.b5m-rank-table tr.b5m-rank-pending td[data-label]{display:none}}\
@media(prefers-reduced-motion:reduce){.b5m *,.b5m *::before,.b5m *::after,.b5m-tower-dialog *{transition:none!important;animation:none!important}}\
';

/* small original line icons (24×24, stroke = currentColor) */
var ICONS = {
	eye: ['M2 12s3.5-7 10-7 10 7 10 7-3.5 7-10 7S2 12 2 12Z', 'M9 12a3 3 0 1 0 6 0a3 3 0 1 0-6 0'],
	eyeOff: ['M3 3l18 18', 'M10 5.2c.7-.1 1.3-.2 2-.2 6.5 0 10 7 10 7s-1 2-3 3.8', 'M6.1 6.1C3.5 8.3 2 12 2 12s3.5 7 10 7c1.6 0 3.1-.4 4.5-1.1', 'M9.9 9.9a3 3 0 0 0 4.2 4.2'],
	signal: ['M4 20v-3', 'M9 20v-7', 'M14 20V9', 'M19 20V4'],
	conn: ['M3 12a9 9 0 1 0 18 0a9 9 0 1 0-18 0', 'M3 12h18', 'M12 3c3 3.5 3 14.5 0 18', 'M12 3c-3 3.5-3 14.5 0 18'],
	apn: ['M4.5 15a3.5 3.5 0 1 0 7 0a3.5 3.5 0 1 0-7 0', 'M10.5 12.5L20 3.5', 'M16.5 7l2.5 2.5', 'M14 9.5l2 2'],
	bands: ['M3 12h3l2.5-6 4 12 3-9 2 3H21'],
	tower: ['M10.5 8a1.5 1.5 0 1 0 3 0a1.5 1.5 0 1 0-3 0', 'M12 9.5L8 21', 'M12 9.5L16 21', 'M9.3 17h5.4',
		'M7.5 3.5a6.4 6.4 0 0 0 0 9', 'M16.5 3.5a6.4 6.4 0 0 1 0 9'],
	ttl: ['M5 13a7 7 0 1 0 14 0a7 7 0 1 0-14 0', 'M12 9.5V13l2.5 1.8', 'M10 3h4'],
	guard: ['M12 3l7.5 3v5.5c0 4.6-3.2 8.2-7.5 9.5-4.3-1.3-7.5-4.9-7.5-9.5V6z', 'M8.8 12.2l2.3 2.3 4.3-4.6'],
	speed: ['M4.5 17a7.5 7.5 0 1 1 15 0', 'M12 17l3.8-4.6'],
	lock: ['M6 11h12v9H6z', 'M8.5 11V8a3.5 3.5 0 0 1 7 0v3'],
	unlock: ['M6 11h12v9H6z', 'M8.5 11V8a3.5 3.5 0 0 1 6.8-1.2'],
	rank: ['M4 19h16', 'M6 16v-4h3v4', 'M11 16V9h3v7', 'M16 16V5h3v11'],
	reset: ['M4 10a8 8 0 1 1 1 7', 'M4 4v6h6'],
	search: ['M4 10.5a6.5 6.5 0 1 0 13 0a6.5 6.5 0 1 0-13 0', 'M15.5 15.5L20 20']
};

function icon(name) {
	var ns = 'http://www.w3.org/2000/svg', svg = document.createElementNS(ns, 'svg');
	svg.setAttribute('class', 'b5m-ico');
	svg.setAttribute('viewBox', '0 0 24 24');
	svg.setAttribute('aria-hidden', 'true');
	svg.setAttribute('focusable', 'false');
	(ICONS[name] || []).forEach(function(d) {
		var p = document.createElementNS(ns, 'path');
		p.setAttribute('d', d);
		svg.appendChild(p);
	});
	return svg;
}

function uploadMessage(reason) {
	return ({
		timeout: 'Истекло время замера отдачи.',
		http: 'Яндекс отклонил отправку.',
		no_carrier: 'Во время отправки пропала связь LTE.',
		connection: 'Не удалось подключиться к серверу отдачи.',
		incomplete: 'Яндекс не подтвердил полную отправку.'
	})[reason] || '';
}

function sampleSummary(data) {
	return data.sample_count ? 'Замеры: приём ' + data.download_samples + '/' + data.sample_count +
		', отдача ' + data.upload_samples + '/' + data.sample_count + '.' : '';
}

function formatRate(value) {
	return Number.isFinite(value) ? value.toLocaleString('ru-RU') + ' Мбит/с' : '—';
}

function num(v) {
	if (v == null || v === '')
		return null;
	var n = Number(v);
	return isNaN(n) ? null : n;
}

/* 0 = none, 1..5 = poor..excellent */
function grade(m, v) {
	if (v == null)
		return 0;
	var t = METRICS[m].t, g = 1;
	for (var i = 0; i < t.length; i++)
		if (v >= t[i])
			g = i + 2;
	return g;
}

function pct(m, v) {
	var M = METRICS[m];
	return Math.max(0, Math.min(100, (v - M.min) * 100 / (M.max - M.min)));
}

function overall(s) {
	if (!(s.lte_signal_valid === 'Y' || s.lte_signal_valid === '1'))
		return 0;
	var r = grade('rsrp', num(s.rsrp_dbm)), q = grade('sinr', num(s.sinr_db));
	if (!r)
		return 0;
	return q ? Math.min(r, q + 1) : r;
}

function pill(text, color) {
	return E('span', { 'class': 'b5m-pill', 'style': 'background:' + color }, text);
}

function opColor(name) {
	var k = String(name || '').replace(/_/g, ' ').trim().toLowerCase();
	if (OP_COLORS[k])
		return OP_COLORS[k];
	for (var key in OP_COLORS)
		if (k.indexOf(key) >= 0)
			return OP_COLORS[key];
	var h = 0;
	for (var i = 0; i < k.length; i++)
		h = (h * 31 + k.charCodeAt(i)) >>> 0;
	return 'hsl(' + (h % 360) + ',55%,42%)';
}

function opBadge(name) {
	var label = String(name || '—').replace(/_/g, ' ');
	var c = opColor(label);
	var dark = (c === '#ffe500' || c === '#ffdd2d' || c === '#000000');
	return E('span', {
		'class': 'b5m-opbadge' + (dark && c !== '#000000' ? ' dark' : ''),
		'style': 'background:' + c + (c === '#000000' ? ';color:#fff' : '')
	}, label);
}

function card(title, help, children, actions, ico, control) {
	var heading = E('h3', {}, [icon(ico), title]);
	var id = 'b5m-help-' + ico;
	var hint = help ? E('p', { 'id': id, 'class': 'b5m-help', hidden: '' }, help) : '';
	var toggle = help ? E('button', { type: 'button', 'class': 'b5m-i', 'aria-label': 'Подсказка: ' + title,
		'aria-controls': id, 'aria-expanded': 'false', click: function() {
			hint.hidden = !hint.hidden;
			toggle.setAttribute('aria-expanded', String(!hint.hidden));
		} }, E('span', { 'aria-hidden': 'true' }, 'i')) : '';
	return E('div', { 'class': 'b5m-card' }, [
		E('div', { 'class': 'b5m-card-head' }, [heading, control || '', toggle]), hint
	].concat(children, actions ? [E('div', { 'class': 'b5m-actions' }, actions)] : []));
}

function tile(label, ref, cls) {
	ref.el = E('b', {}, '—');
	return E('div', { 'class': 'b5m-tile' + (cls ? ' ' + cls : '') }, [E('small', {}, label), ref.el]);
}

function caReportAge(value) {
	if (!/^\d+$/.test(value || '')) return '';
	var seconds = Math.floor(Number(value) / 1000);
	return seconds < 60 ? seconds + ' с назад' : Math.floor(seconds / 60) + ' мин назад';
}

/* LWCLASH (H112) is an event, not a periodic state report. Three different things are kept apart:
 *   - no report at all            -> "нет данных", never "0";
 *   - SCells configured (H112)    -> count from the LAST report, with its age when known;
 *   - active flags (H60/LCACELL)  -> raw flags, cell-index meaning not confirmed (see caActivationText).
 * s.eps_registered: 'Y' / 'N' only when a real source gave it; anything else = unknown. */
var CA_OLD_MS = 60000;

function caReportText(s) {
	if (s.eps_registered === 'N') return 'Нет регистрации LTE';
	var count = /^[0-4]$/.test(s.ca_report_scells || '') ? s.ca_report_scells : '';
	if (s.ca_h112_known === '0' || count === '')
		return 'Нет данных о доп. несущих (отчёт LWCLASH не получен)';
	var ageMs = /^\d+$/.test(s.ca_report_age_ms || '') ? Number(s.ca_report_age_ms) : null;
	var age = caReportAge(s.ca_report_age_ms);
	var note = ageMs == null ? ' · возраст неизвестен'
		: ageMs >= CA_OLD_MS ? ' · старше минуты, текущее состояние не подтверждено' : '';
	return 'Настроено доп. несущих (LWCLASH): ' + count + ' · отчёт ' + (age || 'без времени') + note;
}

function caNum(v) {
	return /^\d+$/.test(v == null ? '' : String(v)) ? String(v) : '';
}

/* one SCell: band only if it is known (derived from DL in the shell), UL only if the report has it */
function caScellText(c, idx) {
	var band = c.band ? 'B' + c.band
		: c.band_candidates ? 'диапазон не определён (B' + String(c.band_candidates).split(',').join('/B') + ')'
		: 'диапазон не определён';
	var out = 'SCell' + (idx != null ? idx : c.i != null ? c.i : '') + ': ' + band;
	var dl = c.dl_mhz || '';
	out += ' · DL ' + (dl ? dl + ' МГц' : '—');
	if (c.ul_mhz) out += ' · UL ' + c.ul_mhz + ' МГц';
	var bw = c.dl_bw_mhz || c.dl_bw;
	if (bw && bw !== '?') out += ' · ' + bw + ' МГц';
	if (c.mimo != null && c.mimo !== '') out += ' · MIMO код ' + c.mimo;
	return out;
}

/* H60 (LCACELL): raw "actived" flags. Index semantics are not confirmed. */
function caActivationText(known, binary, active, total, ageMs) {
	if (known !== '1') return 'LCACELL: отчётов не было';
	if (binary !== '1' || active === '' || active == null)
		return 'LCACELL: формат значений не подтверждён';
	var age = caReportAge(ageMs);
	var timing = age ? ' · отчёт ' + age : ' · возраст неизвестен';
	if (age && Number(ageMs) >= CA_OLD_MS) timing += ' · старше минуты';
	return 'LCACELL: флаг actived=1 у ' + active + ' из 8 ячеек' + timing + ' (смысл индекса не подтверждён' +
		(caNum(total) ? ', отчётов: ' + total : '') + ')';
}

function caStatusParts(s) {
	var parts = [caReportText(s)];
	(Array.isArray(s.ca_scells) ? s.ca_scells : []).forEach(function(c, i) {
		parts.push(caScellText(c, i + 1));
	});
	if (s.ca_h60_known != null)
		parts.push(caActivationText(s.ca_h60_known, s.ca_h60_values_binary, s.ca_h60_active, s.ca_h60_total, s.ca_h60_age_ms));
	return parts;
}

function readStatus() {
	return fs.exec('/usr/libexec/b535-modem-status', []).then(function(r) {
		if (r.code !== 0)
			throw new Error((r.stderr || r.stdout || 'ошибка чтения').trim());
		return JSON.parse(r.stdout);
	});
}

function readSignal() {
	return fs.read('/sys/module/ltev41ro/parameters/radio').then(function(text) {
		var s = parseFirstKV(text);
		function metric(name) {
			return s[name] === '255' ? null : s[name];
		}
		return {
			lte_signal_valid: s.lte_fields_present,
			samples: s.samples,
			rsrp_dbm: metric('rsrp_raw'),
			rsrq_db: metric('rsrq_raw'),
			sinr_db: metric('sinr_raw'),
			rssi_dbm: metric('rssi_raw')
		};
	});
}

function ctl() {
	var args = Array.prototype.slice.call(arguments);
	return fs.exec('/usr/libexec/b535-modem-ctl', args).then(function(r) {
		if (r.code !== 0)
			throw new Error((r.stderr || r.stdout || 'ошибка команды').trim());
		return (r.stdout || '').trim();
	});
}

/* long operation: started detached by b535-modem-ctl (rpcd kills exec after 30 s), then polled */
function ctlJob() {
	var args = Array.prototype.slice.call(arguments);
	var onProgress = typeof args[args.length - 1] === 'function' ? args.pop() : null;
	var limit = onProgress ? 1800 : 90;
	return ctl.apply(null, args).then(function() {
		return new Promise(function(resolve, reject) {
			var tries = 0;
			(function poll() {
				window.setTimeout(function() {
					ctl('job').then(function(out) {
						var m = out.match(/^state=done rc=(\d+)\n?([\s\S]*)$/);
						if (m) {
							if (m[1] === '0') resolve(m[2].trim());
							else reject(new Error(m[2].trim() || 'ошибка команды'));
						}
						else if (++tries > limit) reject(new Error('Начатая операция ещё не завершилась.'));
						else if (onProgress) onProgress().then(poll, poll);
						else poll();
					}).catch(reject);
				}, 2000);
			})();
		});
	});
}

/* "key=value key=value" lines -> objects (scan results, lock state, apn) */
function parseKV(text) {
	return String(text || '').split('\n').map(function(line) {
		var o = {}, n = 0;
		line.replace(/([a-z_0-9]+)=("[^"]*"|\S+)/gi, function(_, k, v) {
			o[k.toLowerCase()] = v.replace(/^"|"$/g, '');
			n++;
		});
		return n ? o : null;
	}).filter(Boolean);
}

function kvAll(text) {
	return parseKV(text).reduce(function(o, x) { return Object.assign(o, x); }, {});
}

function parseFirstKV(text) {
	return parseKV(text)[0] || {};
}

function maskOf(list) {
	var bits = 0n;
	list.forEach(function(b) { bits |= (1n << BigInt(b - 1)); });
	return bits.toString(16).padStart(16, '0');
}

function bandsOf(mask) {
	try {
		var m = BigInt('0x' + String(mask).replace(/^0x/i, ''));
		return BANDS.filter(function(x) { return m & (1n << BigInt(x.b - 1)); }).map(function(x) { return x.b; });
	} catch (e) {
		return null;
	}
}

function caSnapshotText(text) {
	var lines = text.trim().split('\n');
	var cfg = parseFirstKV(lines[0]);
	var parts = [];
	if (/^[0-9a-f]{16}$/i.test(cfg.mask || '')) {
		var actual = bandsOf(cfg.mask);
		parts.push('Маска модема: ' + (actual.length ? actual.map(function(b) { return 'B' + b; }).join(', ') : 'нет диапазонов'));
		if (/^[0-9a-f]{16}$/i.test(cfg.configured_mask || '') &&
		    cfg.mask.toLowerCase() !== cfg.configured_mask.toLowerCase())
			parts.push('Маска отличается от сохранённой (' + cfg.configured_mask + ')');
	}
	if (cfg.lock === 'freq' || cfg.lock === 'cell')
		parts.push('Привязка: EARFCN ' + (cfg.earfcn || '—') + (cfg.lock === 'cell' ? ', PCI ' + (cfg.pci || '—') : ''));
	else if (cfg.lock === 'none')
		parts.push('Привязка снята');
	var radio = parseKV(text);
	var report = radio.find(function(row) { return row.scell_num != null; }) || {};
	var fresh = radio.find(function(row) { return row.ca_fresh; }) || {};
	/* Registration only from the modem reply (registration=yes|no|unknown in the ca-status header).
	 * No literal 'Y': when the modem did not answer, the state stays unknown and nothing is claimed. */
	var eps = cfg.registration === 'yes' ? 'Y' : cfg.registration === 'no' ? 'N' : undefined;
	if (eps == null) parts.push('Регистрация LTE: неизвестно');
	var h112known = fresh.known != null ? fresh.known : undefined;
	parts.push(caReportText({ eps_registered: eps, ca_h112_known: h112known,
		ca_report_scells: report.scell_num,
		ca_report_age_ms: fresh.total != null && fresh.total === report.total ? fresh.age_ms : '' }));
	if (eps !== 'N') {
		radio.filter(function(row) { return row.ca_scell; }).forEach(function(row) {
			var n = Number(row.idx);
			parts.push(caScellText({ band: row.band, band_candidates: row.band_candidates, dl_mhz: row.dl_mhz,
				ul_mhz: row.ul_mhz, dl_bw_mhz: row.dl_bw_mhz, mimo: row.mimo }, isNaN(n) ? '' : n + 1));
		});
	}
	if (fresh.rejected != null) parts.push('Отклонено H112: ' + fresh.rejected);
	var activation = radio.find(function(row) { return row.ca_lcacell && row.known != null; });
	if (activation) {
		var active = radio.filter(function(row) { return row.ca_lcacell && row.actived === '1'; }).length;
		var cells = radio.filter(function(row) { return row.ca_lcacell && row.actived != null; }).length;
		parts.push(caActivationText(activation.known, activation.values_binary,
			cells === 8 ? String(active) : '', activation.total, activation.age_ms));
	}
	return parts.join(' · ');
}

function scanIdentifier(value, max) {
	var text = String(value == null ? '' : value);
	return /^\d{1,10}$/.test(text) && Number(text) <= max ? String(Number(text)) : '—';
}

function pdpToNum(v) {
	v = String(v || '').toUpperCase();
	if (v === '1' || v === 'IP' || v === 'IPV4') return '1';
	if (v === '2' || v === 'IPV6') return '2';
	if (v === '3' || v === 'IPV4V6') return '3';
	return '3';
}

function copyText(text) {
	if (navigator.clipboard && navigator.clipboard.writeText)
		return navigator.clipboard.writeText(text);
	var ta = document.createElement('textarea');
	ta.value = text;
	document.body.appendChild(ta);
	ta.select();
	try { document.execCommand('copy'); } catch (e) {}
	document.body.removeChild(ta);
	return Promise.resolve();
}

function applyNotice() {
	ui.addNotification(null, E('p', {}, 'Применяется, связь переподключится (до ~40 с)'), 'info');
}

return view.extend({
	handleSaveApply: null,
	handleSave: null,
	handleReset: null,

	load: function() {
		return Promise.all([
			readStatus().catch(function(e) { return { _error: e.message }; }),
			ctl('apn', 'get').then(function(t) { return { ok: true, raw: t, kv: parseFirstKV(t) }; },
				function(e) { return { ok: false, err: e.message }; }),
			ctl('bands', 'get').then(function(t) { return parseFirstKV(t); }, function() { return {}; }),
			ctl('lock', 'get').then(function(t) { return parseFirstKV(t); }, function() { return {}; }),
			uci.load('network').catch(function() {}),
			fs.exec('/usr/libexec/b535-watchdog-status', []).then(function(r) {
				return r.code === 0 ? kvAll(r.stdout || '') : null;
			}, function() { return null; }),
			fs.read('/etc/nftables.d/90-b535-lte-ttl.nft').then(function(text) {
				var match = /^# TTL (\d+)$/m.exec(text);
				return match ? match[1] : null;
			}, function() { return null; }),
			fs.trimmed('/proc/sys/net/ipv4/ip_default_ttl').then(function(value) {
				return /^\d{1,3}$/.test(value) && +value > 0 && +value <= 255 ? value : null;
			})
		]);
	},

	render: function(data) {
		var self = this, st = data[0] || {}, cap = data[1] || {}, bandsInfo = data[2] || {}, lockInfo = data[3] || {};
		var canWrite = !!cap.ok;
		var supportedMask = String(bandsInfo.supported || '').toLowerCase().replace(/^0x/, '');
		if (!/^[0-9a-f]{16}$/.test(supportedMask)) supportedMask = ALL_MASK;
		var hist = { rsrp: [], sinr: [] };
		var lastSignalSample;
		var signalBusy = false;
		var ui_ = {};

		/* ---------- signal ---------- */
		var bars = [];
		for (var i = 0; i < 5; i++)
			bars.push(E('span', { 'style': 'height:' + (8 + i * 8) + 'px' }));
		ui_.level = E('div', { 'class': 'b5m-level' }, '—');
		ui_.levelsub = E('div', { 'class': 'b5m-levelsub' }, '');

		var metricEls = {};
		['rsrp', 'sinr', 'rsrq', 'rssi'].forEach(function(m) {
			var M = METRICS[m];
			metricEls[m] = {
				val: E('span', { 'class': 'b5m-mval' }, '—'),
				tag: E('span', {}, ''),
				dot: E('div', { 'class': 'b5m-dot', 'style': 'left:0;display:none' })
			};
			metricEls[m].box = E('div', { 'class': 'b5m-metric', 'title': M.help }, [
				E('div', { 'class': 'b5m-mhead' }, [
					E('span', {}, [E('span', { 'class': 'b5m-mname' }, M.name), ' ', metricEls[m].tag]),
					metricEls[m].val
				]),
				E('div', { 'class': 'b5m-track' }, metricEls[m].dot)
			]);
		});

		var svgNS = 'http://www.w3.org/2000/svg';
		var chart = document.createElementNS(svgNS, 'svg');
		chart.setAttribute('class', 'b5m-chart');
		chart.setAttribute('viewBox', '0 0 600 46');
		chart.setAttribute('preserveAspectRatio', 'none');

		var speedResult = E('p', { 'role': 'status', 'class': 'b5m-vh' });
		var speedTTL = E('span', { 'class': 'b5m-speed-ttl', hidden: '' });
		var appliedTTL = data[6];
		var speedItems = [
			{ key: 'download_mbps', name: 'Приём', unit: 'Мбит/с', rate: true },
			{ key: 'upload_mbps', name: 'Отдача', unit: 'Мбит/с', rate: true },
			{ key: 'latency_ms', name: 'Отклик', unit: 'мс' }
		].map(function(item) {
			item.value = E('span', {}, '—');
			item.meter = item.rate ? E('meter', { min: 0, max: 25, value: 0, 'aria-label': item.name }) : null;
			item.scale = item.rate ? E('span', { 'class': 'b5m-speed-scale' }, '0–25 Мбит/с') : null;
			item.node = E('div', { 'class': 'b5m-speed-item' + (item.rate ? ' b5m-rate' : '') }, [
				E('dt', {}, item.rate ? item.name : item.name + ', ' + item.unit), E('dd', {}, item.value)
			].concat(item.rate ? [item.meter, item.scale] : [speedTTL]));
			return item;
		});
		function showSpeed(data) {
			var peak = Math.max(data.download_mbps || 0, data.upload_mbps || 0);
			var max = [25, 50, 100, 250, 500, 1000].find(function(limit) { return limit >= peak; }) ||
				Math.ceil(peak / 1000) * 1000;
			speedItems.forEach(function(item) {
				var value = data[item.key];
				item.value.textContent = Number.isFinite(value) ? value.toLocaleString('ru-RU', { useGrouping: false }) : '—';
				item.value.classList.toggle('b5m-wide-rate', item.value.textContent.length > 6);
				if (item.meter) {
					item.meter.max = max;
					item.meter.value = Number.isFinite(value) ? value : 0;
					var range = '0–' + max.toLocaleString('ru-RU') + ' Мбит/с';
					var upload = item.key === 'upload_mbps';
					var count = upload ? data.upload_samples : data.download_samples;
					item.meter.title = range;
					item.scale.textContent = data.sample_count ? item.unit + ' · ' + count + '/' + data.sample_count : range;
					var error = upload && uploadMessage(data.upload_error);
					if (error) {
						item.scale.textContent = ({ timeout: 'Тайм-аут', no_carrier: 'Нет связи', http: 'Отказ HTTP',
							connection: 'Нет связи', incomplete: 'Неполный' }[data.upload_error] || 'Ошибка') +
							(data.sample_count ? ' · ' + count + '/' + data.sample_count : '');
					}
					item.scale.title = [range, sampleSummary(data), error].filter(Boolean).join(' ');
				}
			});
		}
		function speedError(message) {
			speedBody.setAttribute('data-error', '');
			speedResult.className = 'b5m-speed-error';
			speedResult.textContent = message;
		}
		var speedButton = E('button', { 'type': 'button', 'aria-label': 'Измерить скорость', title: 'Измерить скорость', 'class': 'cbi-button cbi-button-action b5m-speed-action',
			'click': function() {
				if (speedButton.disabled) return;
				speedButton.disabled = true;
				speedButton.setAttribute('aria-busy', 'true');
				var messages = {
					lte_down: 'LTE-подключение не поднято.',
					no_carrier: 'LTE зарегистрирован, но канал передачи данных не готов.',
					no_curl: 'Для замера нужен пакет curl.',
					busy: 'На роутере уже выполняется замер.',
					no_probes: 'Серверы Яндекса недоступны через LTE.',
					invalid_probes: 'Сервис Яндекса вернул неизвестный формат серверов.',
					io_error: 'Не удалось подготовить данные для отправки.'
				};
				showSpeed({});
				var customTTL = appliedTTL !== null && +appliedTTL > 0;
				var ttl = appliedTTL === null ? null : customTTL ? appliedTTL : data[7];
				speedTTL.textContent = 'TTL ' + (ttl || '—');
				speedTTL.title = ttl ? (customTTL ? 'Заданный TTL' : 'Системный TTL') : 'TTL недоступен';
				speedTTL.hidden = false;
				speedBody.removeAttribute('data-error');
				speedResult.className = 'b5m-vh';
				speedResult.textContent = 'Измеряю скорость через LTE…';
				return ctlJob('speed').then(function(text) {
					var data = JSON.parse(text);
					showSpeed(data);
					if (data.error || !speedItems.some(function(item) { return Number.isFinite(data[item.key]); })) {
						speedError(messages[data.error] || uploadMessage(data.upload_error) || 'Яндекс не вернул результатов замера.');
					} else {
						speedResult.textContent = [sampleSummary(data), uploadMessage(data.upload_error)].filter(Boolean).join(' ');
					}
				}).catch(function() {
					speedError('Не удалось выполнить замер на роутере.');
				}).finally(function() {
					speedButton.disabled = false;
					speedButton.removeAttribute('aria-busy');
				});
			}
		}, [E('span', { 'class': 'b5m-start-label' }, ['Измерить', E('span', { 'class': 'b5m-label-more' }, ' скорость')]),
			E('span', { 'class': 'b5m-busy-label' }, 'Измеряю…')]);

		var signalInterval = E('select', { 'class': 'cbi-input-select', 'change': function() {
			var seconds = Number(signalInterval.value);
			poll.remove(refreshSignal);
			poll.add(refreshSignal, seconds);
			refreshSignal();
		} }, [1, 3, 5].map(function(seconds) {
			return E('option', { value: seconds, selected: seconds === 3 ? '' : null },
				seconds.toLocaleString('ru-RU') + ' с');
		}));
		var signalCard = card('Уровень сигнала',
			'Общая оценка учитывает силу (RSRP) и чистоту (SINR) сигнала. ' +
			'График показывает последние 3 минуты. Модем может передавать новые данные реже выбранного интервала.', [
			E('div', { 'class': 'b5m-hero' }, [
				E('div', { 'class': 'b5m-bars' }, bars),
				E('div', {}, [ui_.level, ui_.levelsub]),
				E('div', { 'class': 'b5m-chartbox' }, [
					chart,
					E('div', { 'class': 'b5m-legend' }, [
						E('span', {}, [E('i', { 'style': 'background:#2e7dd7' }), 'RSRP']),
						E('span', {}, [E('i', { 'style': 'background:#2e9e5b' }), 'SINR']),
						E('span', {}, '3 мин')
					])
				])
			]),
			E('div', { 'class': 'b5m-metrics' }, [metricEls.rsrp.box, metricEls.sinr.box, metricEls.rsrq.box, metricEls.rssi.box])
		], null, 'signal', E('label', { 'class': 'b5m-signal-refresh', title: 'Частота обновления сигнала' },
			[E('span', { 'class': 'b5m-vh' }, 'Обновлять сигнал каждые'), signalInterval]));

		signalCard.classList.add('b5m-signal');
		var speedBody = E('div', { 'class': 'b5m-speed-body' }, [
			E('dl', { 'class': 'b5m-speed-grid', 'aria-label': 'Результаты замера скорости' },
				speedItems.map(function(item) { return item.node; })),
			speedResult
		]);
		var speedCard = card('Скорость · Яндекс', null, [speedBody], null, 'speed', speedButton);
		speedCard.classList.add('b5m-speed');

		/* ---------- connection ---------- */
		var T = {};
		['operator', 'number', 'state', 'band', 'freq', 'earfcn', 'bw', 'ip', 'towerband', 'towerearfcn', 'ca'].forEach(function(k) { T[k] = {}; });
		var reconnectButton = E('button', { 'type': 'button', 'aria-label': 'Подключить LTE после SIM', title: 'Подключить LTE после установки SIM', 'class': 'cbi-button cbi-button-action',
			'click': ui.createHandlerFn(this, function() {
				if (!window.confirm('Переподключить LTE после установки SIM? Мобильный интернет может ненадолго прерваться.'))
					return;
				var notice = ui.addNotification(null, E('p', {}, 'Проверяю регистрацию и переподключаю LTE…'), 'info');
				return ctlJob('sim-reconnect').then(function() {
					ui.addNotification(null, E('p', {}, 'Модем получил IP. Состояние подключения обновится на странице.'), 'info');
				}).catch(function(e) {
					var reason = /no bearer/.test(e.message) ? 'нет LTE-адреса после поиска. Проверьте SIM и сигнал.' : e.message;
					ui.addNotification(null, E('p', {}, 'Не удалось переподключить LTE: ' + reason), 'danger');
				}).finally(function() { if (notice && notice.parentNode) notice.parentNode.removeChild(notice); });
			})
		}, ['Подключить LTE', E('span', { 'class': 'b5m-label-more' }, 'после SIM')]);
		var numberTile = tile('Номер', T.number, 'hi b5m-numrow');
		var numberActions = E('span', { 'class': 'b5m-number-actions' });
		numberTile.appendChild(numberActions);
		var connCard = card('Подключение', 'Оператор, номер SIM и параметры текущей вышки. Агрегация показана по последнему отчёту модема.', [
			E('div', { 'class': 'b5m-tiles b5m-conn-tiles' }, [
				tile('Оператор', T.operator, 'hi'), numberTile,
				tile('Состояние', T.state), tile('IP-адрес', T.ip),
				tile('Диапазон', T.band), tile('Частота приёма', T.freq),
				tile('Ширина канала', T.bw), tile('Агрегация', T.ca)
			])
		], null, 'conn', reconnectButton);
		connCard.classList.add('b5m-connection');

		function drawChart(now) {
			while (chart.firstChild)
				chart.removeChild(chart.firstChild);
			[['rsrp', '#2e7dd7'], ['sinr', '#2e9e5b']].forEach(function(p) {
				var h = hist[p[0]];
				if (h.length < 2)
					return;
				var pts = h.map(function(point) {
					var x = (1 - (now - point.time) / SIGNAL_HISTORY_MS) * 600;
					var y = 43 - pct(p[0], point.value) * 0.40;
					return x.toFixed(1) + ',' + y.toFixed(1);
				}).join(' ');
				var pl = document.createElementNS(svgNS, 'polyline');
				pl.setAttribute('points', pts);
				pl.setAttribute('fill', 'none');
				pl.setAttribute('stroke', p[1]);
				pl.setAttribute('stroke-width', '2.5');
				pl.setAttribute('stroke-linejoin', 'round');
				pl.setAttribute('vector-effect', 'non-scaling-stroke');
				chart.appendChild(pl);
			});
		}

		function renderOperator(s) {
			var name = (s.operator || '').replace(/_/g, ' ').trim();
			var plmn = s.plmn || '';
			if (!name && !plmn) {
				dom.content(T.operator.el, '—');
				return;
			}
			dom.content(T.operator.el, E('span', {}, [
				E('span', { 'class': 'b5m-opname' }, name || '—'),
				plmn ? E('span', { 'class': 'b5m-oplmn' }, plmn) : ''
			]));
		}

		var displayedNumber;
		function renderNumber(s) {
			var n = s.number && s.number !== 'none' ? String(s.number) : '';
			if (n === displayedNumber) return;
			displayedNumber = n;
			if (!n) {
				dom.content(numberActions, []);
				dom.content(T.number.el, E('span', { 'style': 'color:var(--b5m-mute);font-weight:500' }, 'не записан на SIM'));
				return;
			}
			var value = E('span', { id: 'b5m-sim-number' });
			var visible = false;
			var toggle = E('button', { type: 'button', 'class': 'b5m-copy', 'aria-controls': value.id,
				click: function() { visible = !visible; showNumber(); }
			});
			function showNumber() {
				var label = visible ? 'Скрыть номер' : 'Показать номер';
				toggle.title = label;
				toggle.setAttribute('aria-label', label);
				dom.content(toggle, icon(visible ? 'eyeOff' : 'eye'));
				dom.content(value, visible ? n : [
					E('span', { 'aria-hidden': 'true' }, '••••••'),
					E('span', { 'class': 'b5m-vh' }, 'Номер скрыт')
				]);
			}
			showNumber();
			dom.content(T.number.el, value);
			dom.content(numberActions, [
				toggle,
				E('button', {
					'class': 'b5m-copy', 'type': 'button', 'title': 'Копировать', 'aria-label': 'Копировать номер',
					'click': function(ev) {
						ev.preventDefault();
						copyText(n).then(function() {
							ui.addNotification(null, E('p', {}, 'Номер скопирован'), 'info');
						});
					}
				}, '⧉')
			]);
		}

		function updateSignal(s) {
			var g = overall(s), L = LEVELS[g];
			bars.forEach(function(b, i) { b.style.background = (i < g) ? L.color : ''; });
			ui_.level.textContent = s._error ? 'Нет данных' : L.name;
			ui_.level.style.color = L.color;
			var state = self.cur || {};
			ui_.levelsub.textContent = s._error ? 'Сигнал недоступен' : g
				? (state.band ? 'LTE B' + state.band : 'LTE') + (state.dl_mhz ? ' · ' + state.dl_mhz + ' МГц' : '')
				: 'Модем не видит сеть';

			var vals = { rsrp: num(s.rsrp_dbm), sinr: num(s.sinr_db), rsrq: num(s.rsrq_db), rssi: num(s.rssi_dbm) };
			Object.keys(metricEls).forEach(function(m) {
				var v = g ? vals[m] : null, e = metricEls[m];
				if (v == null) {
					e.val.textContent = '—';
					e.dot.style.display = 'none';
					e.tag.textContent = '';
					return;
				}
				var gl = LEVELS[grade(m, v)];
				e.val.textContent = v + ' ' + METRICS[m].unit;
				e.dot.style.display = '';
				e.dot.style.left = pct(m, v) + '%';
				e.dot.style.borderColor = gl.color;
				dom.content(e.tag, pill(gl.name, gl.color));
			});

			var now = performance.now();
			var newSample = g && s.samples !== undefined && s.samples !== lastSignalSample;
			['rsrp', 'sinr'].forEach(function(m) {
				var points = hist[m];
				while (points.length && now - points[0].time > SIGNAL_HISTORY_MS)
					points.shift();
				if (newSample && vals[m] != null)
					points.push({ time: now, value: vals[m] });
			});
			if (newSample)
				lastSignalSample = s.samples;
			drawChart(now);
		}

		function refreshSignal() {
			if (signalBusy)
				return;
			signalBusy = true;
			return readSignal().then(updateSignal, function(e) {
				updateSignal({ _error: e.message });
			}).finally(function() { signalBusy = false; });
		}

		function update(s) {
			if (s._error) {
				T.ca.el.textContent = 'Нет данных';
				return;
			}

			var reg = s.eps_registered === 'Y';
			dom.content(T.state.el, reg ? pill('В сети', '#2e9e5b')
				: s.eps_registered === 'N' ? pill('Нет регистрации', '#d64545')
				: pill('Регистрация неизвестна', '#8a8f98'));
			T.band.el.textContent = s.band ? 'B' + s.band + (function() {
				var x = BANDS.filter(function(z) { return z.b == s.band; })[0];
				return x ? ' (' + x.f + ' МГц ' + x.d + ')' : '';
			})() : '—';
			T.freq.el.textContent = s.dl_mhz ? s.dl_mhz + ' МГц' : '—';
			T.ca.el.textContent = caStatusParts(s).join(' · ');
			T.towerband.el.textContent = s.band ? 'B' + s.band + (s.dl_mhz ? ' · ' + s.dl_mhz + ' МГц' : '') : '—';
			T.towerearfcn.el.textContent = s.earfcn_est || '—';
			T.bw.el.textContent = s.dl_bw_mhz ? s.dl_bw_mhz + ' МГц' : '—';
			T.ip.el.textContent = s.ip || '—';
			renderOperator(s);
			renderNumber(s);

			/* lock from status.lock* preferred */
			if (s.lock)
				showLockFrom(s.lock, s.lock_earfcn, s.lock_pci);

			self.cur = s;
			chipRefresh();
		}

		/* ---------- APN ---------- */
		var apnSec = uci.get('network', 'lte') ? 'lte' : null;
		var apnKv = cap.kv || {};
		var f = {
			apn: E('input', { 'class': 'cbi-input-text', 'placeholder': 'пусто = из SIM' }),
			user: E('input', { 'class': 'cbi-input-text', 'placeholder': 'обычно пусто' }),
			pass: E('input', { 'class': 'cbi-input-password', 'type': 'password', 'placeholder': 'обычно пусто' }),
			auth: E('select', { 'class': 'cbi-input-select' }, [
				E('option', { 'value': '0' }, 'Нет'), E('option', { 'value': '1' }, 'PAP'),
				E('option', { 'value': '2' }, 'CHAP')
			]),
			pdp: E('select', { 'class': 'cbi-input-select' }, [
				E('option', { 'value': '1' }, 'IPv4'), E('option', { 'value': '3' }, 'IPv4 + IPv6'),
				E('option', { 'value': '2' }, 'IPv6')
			])
		};
		if (apnKv.apn != null || apnKv.pdp != null) {
			f.apn.value = apnKv.apn || '';
			f.user.value = apnKv.user || '';
			f.pass.value = apnKv.pass || '';
			f.auth.value = String(apnKv.auth != null ? apnKv.auth : '0');
			f.pdp.value = pdpToNum(apnKv.pdp);
		} else if (apnSec) {
			f.apn.value = uci.get('network', 'lte', 'apn') || '';
			f.user.value = uci.get('network', 'lte', 'username') || '';
			f.pass.value = uci.get('network', 'lte', 'password') || '';
			f.auth.value = uci.get('network', 'lte', 'auth') || '0';
			f.pdp.value = pdpToNum(uci.get('network', 'lte', 'pdptype') || '3');
		}
		var preset = E('select', { 'class': 'cbi-input-select', 'change': function() {
			var x = APN_PRESETS[preset.value];
			if (preset.value === 'auto') {
				f.apn.value = f.user.value = f.pass.value = '';
				f.auth.value = '0';
			} else if (x) {
				f.apn.value = x.apn;
				f.user.value = x.u;
				f.pass.value = x.p;
				f.auth.value = x.u ? '1' : '0';
			}
			f.pdp.value = '3';
		} }, [
			E('option', { 'value': 'auto' }, 'Автоматически (из SIM-карты)'),
			E('option', { 'value': 'manual' }, 'Вручную')
		].concat(APN_PRESETS.map(function(x, i) {
			return E('option', { 'value': String(i) }, x.n + ' — ' + x.apn);
		})));
		preset.value = 'manual';
		if (!f.apn.value)
			preset.value = 'auto';
		APN_PRESETS.forEach(function(x, i) {
			if (x.apn === f.apn.value)
				preset.value = String(i);
		});
		['apn', 'user', 'pass'].forEach(function(k) {
			f[k].addEventListener('input', function() { preset.value = 'manual'; });
		});

		function field(label, el, full) {
			return E('label', { 'class': 'b5m-field' + (full ? ' full' : '') }, [E('span', {}, label), el]);
		}
		var apnCard = card('Точка доступа (APN)',
			'Настройки оператора для выхода в интернет. Обычно менять не нужно: модем берёт их с SIM-карты. ' +
			'Выберите оператора или заполните вручную, только если оператор дал свои значения.', [
			E('div', { 'class': 'b5m-form' }, [
				field('Оператор', preset, true),
				field('Имя точки доступа (APN)', f.apn, true),
				field('Логин', f.user), field('Пароль', f.pass),
				field('Авторизация', f.auth), field('Протокол', f.pdp)
			])
		], [
			E('button', {
				'class': 'cbi-button cbi-button-apply', 'disabled': canWrite ? null : '',
				'click': ui.createHandlerFn(this, function() {
					var apnVal = f.apn.value.trim();
					return ctlJob('apn', 'set', apnVal, f.user.value, f.pass.value, f.auth.value, f.pdp.value)
						.then(function() { applyNotice(); })
						.catch(function(e) { ui.addNotification(null, E('p', {}, 'Не удалось: ' + e.message), 'danger'); });
				})
			}, 'Сохранить APN')
		], 'apn');

		/* ---------- bands ---------- */
		var sel = {}, chips = {};
		var curMask = (bandsInfo.mask || '').toLowerCase().replace(/^0x/, '');
		var initBands = curMask ? bandsOf(curMask) : null;
		var allMode = !initBands || !curMask || curMask === supportedMask ||
			curMask.replace(/^0+/, '') === supportedMask.replace(/^0+/, '');
		BANDS.forEach(function(x) {
			sel[x.b] = allMode || (initBands || []).indexOf(x.b) >= 0;
			chips[x.b] = E('button', { type: 'button',
				'class': 'b5m-chip',
				'click': function() {
					if (allMode || !canWrite)
						return;
					sel[x.b] = !sel[x.b];
					chipRefresh();
				}
			}, ['B' + x.b, E('small', {}, x.f + ' · ' + x.d)]);
		});
		var allBox = E('input', { 'type': 'checkbox', 'aria-label': 'Все диапазоны (авто)', 'checked': allMode ? '' : null, 'disabled': canWrite ? null : '',
			'change': function() { allMode = allBox.checked; chipRefresh(); } });
		function chipRefresh() {
			var cur = self.cur && self.cur.band;
			BANDS.forEach(function(x) {
				var c = chips[x.b];
				c.classList.toggle('on', allMode || sel[x.b]);
				c.disabled = allMode || !canWrite;
				c.setAttribute('aria-pressed', String(allMode || !!sel[x.b]));
				c.classList.toggle('dis', c.disabled);
				c.classList.toggle('cur', cur == x.b);
				c.title = (cur == x.b) ? 'Сейчас подключено к этому диапазону' : '';
			});
		}
		var caSnapshot = E('p', { 'class': 'b5m-sub', 'role': 'status' });
		function showBandReadback() {
			return ctl('bands', 'get').then(function(text) {
				var actual = parseFirstKV(text).mask;
				if (!/^[0-9a-f]{16}$/i.test(actual || ''))
					throw new Error('некорректная маска');
				caSnapshot.textContent = 'Маска модема: ' + bandsOf(actual).map(function(b) { return 'B' + b; }).join(', ');
			}).catch(function() { caSnapshot.textContent = 'Текущая маска модема недоступна.'; });
		}
		var allowedBands = bandsOf(supportedMask);
		var presets = [[1, 3], [3, 7], [3, 20], []];
		var presetBar = E('div', { 'class': 'b5m-presets' },
			presets.map(function(bands) {
				var auto = bands.length === 0;
				var supported = bands.every(function(b) { return allowedBands.indexOf(b) >= 0; });
				return E('button', { 'type': 'button', 'class': 'cbi-button', 'disabled': canWrite && supported ? null : '',
					'click': function() {
						allMode = allBox.checked = auto;
						BANDS.forEach(function(x) { sel[x.b] = auto ? allowedBands.indexOf(x.b) >= 0 : bands.indexOf(x.b) >= 0; });
						chipRefresh();
					}
				}, auto ? 'Авто' : bands.map(function(b) { return 'B' + b; }).join('+'));
			}));
		var bandCard = card('Диапазоны LTE',
			'Выберите диапазоны вручную или пресетом, затем нажмите «Применить».', [
			curMask ? '' : E('p', {}, 'Модем не сообщил текущий набор диапазонов.'),
			presetBar,
			E('div', { 'class': 'b5m-chips' }, BANDS.map(function(x) { return chips[x.b]; })),
			caSnapshot
		], [
			E('button', {
				'class': 'cbi-button cbi-button-apply', 'disabled': canWrite ? null : '',
				'click': ui.createHandlerFn(this, function() {
					var list = BANDS.filter(function(x) { return sel[x.b]; }).map(function(x) { return x.b; });
					if (!allMode && !list.length) {
						ui.addNotification(null, E('p', {}, 'Выберите хотя бы один диапазон.'), 'warning');
						return;
					}
					var mask = allMode ? supportedMask : maskOf(list);
					return ctlJob('bands', 'set', mask).then(function() {
						applyNotice();
					}).catch(function(e) { ui.addNotification(null, E('p', {}, 'Не удалось: ' + e.message), 'danger'); }).then(showBandReadback);
				})
			}, 'Применить'),
			E('button', { 'class': 'cbi-button', 'disabled': canWrite ? null : '',
				'click': ui.createHandlerFn(this, function() {
					caSnapshot.textContent = 'Чтение модема…';
					return ctl('ca-status').then(function(text) {
						caSnapshot.textContent = caSnapshotText(text);
					}).catch(function(e) { caSnapshot.textContent = 'Не удалось прочитать модем: ' + e.message; });
				})
			}, 'Проверить модем')
		], 'bands', E('label', { 'class': 'b5m-check', title: 'Все диапазоны (авто)' }, [allBox, 'Авто']));

		/* ---------- tower search & lock ---------- */
		var lockLabel = E('small'), lockValue = E('b');
		var lockState = E('div', { 'class': 'b5m-tile', 'role': 'status' }, [lockLabel, lockValue]);

		function showLockFrom(kind, e, p) {
			var cell = kind === 'cell', fixed = cell || kind === 'freq';
			var channel = e != null && e !== '' ? String(e) : '—';
			var label = cell ? 'Закреплена вышка' : fixed ? 'Закреплена частота' : 'Привязка';
			var value = fixed ? channel + (cell && p != null && p !== '' ? ' · PCI ' + p : '') : 'Авто';
			if (lockValue.textContent === value && lockLabel.textContent === label) return;
			lockState.classList.toggle('locked', fixed);
			lockState.title = fixed ? label + ' · EARFCN ' + channel + (cell && p != null && p !== '' ? ' · PCI ' + p : '') : 'Автоматический выбор вышки';
			dom.content(lockLabel, [icon(fixed ? 'lock' : 'unlock'), label]);
			lockValue.textContent = value;
		}

		/* initial lock: status fields win, else lock get */
		if (st.lock)
			showLockFrom(st.lock, st.lock_earfcn, st.lock_pci);
		else
			showLockFrom(lockInfo.lock, lockInfo.earfcn, lockInfo.pci);

		function lockError(msg) {
			if (/could not be undone/.test(msg))
				return 'Модем не работает на выбранной вышке и не снял привязку — нажмите «Сброс» или перезагрузите роутер.';
			if (/data did not come back/.test(msg))
				return 'Привязка установлена, но интернет не вернулся — подождите минуту или нажмите «Сброс».';
			if (/^busy/.test(msg))
				return 'Модем занят предыдущей операцией, повторите через минуту.';
			if (/previous lock removed/.test(msg))
				return 'Модем не смог работать на выбранной вышке — привязка снята полностью (прежняя тоже), модем сам выберет вышку. Связь вернётся в течение 2–6 минут.';
			if (/lock reverted/.test(msg))
				return 'Модем не смог работать на выбранной ' + 'вышке/частоте за минуту — привязка снята автоматически, связь вернётся в течение 2–6 минут.';
			if (/cell belongs to/.test(msg))
				return 'Это вышка другого оператора: SIM на ней не работает.';
			if (/rejected/.test(msg))
				return 'Модем отклонил привязку.';
			return msg;
		}
		function lockTo(e, p) {
			var args = ['lock', 'own', String(e), String(p)];
			var note = ui.addNotification(null, E('p', {}, 'Привязываю вышку ' + e + '/' + p +
				' и проверяю связь (до минуты)…'), 'info');
			return ctlJob.apply(null, args)
				.then(function() {
					showLockFrom('cell', e, p);
					ui.addNotification(null, E('p', {}, 'Привязка работает, связь есть.'), 'info');
				}).catch(function(err) {
					ui.addNotification(null, E('p', {}, 'Не удалось: ' + lockError(err.message)), 'danger');
					showLockFrom('none');
				}).finally(function() { if (note && note.parentNode) note.parentNode.removeChild(note); });
		}
		function unlock() {
			return ctlJob('lock', 'clear')
				.then(function() {
					showLockFrom('none');
					ui.addNotification(null, E('p', {}, 'Привязка снята.'), 'info');
				})
				.catch(function(err) { ui.addNotification(null, E('p', {}, 'Не удалось: ' + err.message), 'danger'); });
		}

		function scanModal(content) {
			var lk = self.cur && self.cur.lock;
			ui.showModal('Вышки вокруг', [
				(lk === 'cell' || lk === 'freq') ? E('div', { 'class': 'alert-message notice', 'style': 'margin-bottom:8px' },
					'Сейчас действует привязка — модем видит не все вышки. Для полного списка нажмите «Сброс» и повторите поиск.') : '',
				E('div', { 'class': 'b5m-tower-dialog' }, content),
				E('div', { 'class': 'right', 'style': 'margin-top:12px' },
					E('button', { 'class': 'cbi-button', 'click': ui.hideModal }, 'Закрыть'))
			]);
		}

		function sigCell(rsrp) {
			var v = num(rsrp), gl = LEVELS[grade('rsrp', v)];
			var w = v == null ? 0 : pct('rsrp', v);
			return E('div', { 'class': 'b5m-sig' }, [
				E('div', { 'class': 'b5m-sigbar' }, E('i', { 'style': 'width:' + w + '%;background:' + gl.color })),
				E('span', { 'style': 'white-space:nowrap;font-variant-numeric:tabular-nums' },
					v != null ? (v + ' dBm') : '—')
			]);
		}

		function runScan() {
			scanModal(E('p', { 'class': 'spinning' }, 'Сканирование 5–20 с… Интернет может ненадолго пропасть.'));
			return ctlJob('scan').then(function(t) {
				var rows = parseKV(t).filter(function(r) { return r.earfcn || r.pci; });
				var err = parseKV(t).filter(function(r) { return r.state === 'error'; })[0];
				if (err)
					throw new Error('сканирование: cause=' + (err.cause || '?'));
				if (!rows.length)
					return scanModal(E('p', {}, 'Вышки не найдены.'));

				var myPlmn = (self.cur && self.cur.plmn) || '';
				var myEarfcn = self.cur && String(self.cur.earfcn_est || '');
				function own(row) { return !!myPlmn && row.plmn === myPlmn; }
				rows.sort(function(a, b) { return Number(own(b)) - Number(own(a)); });

				scanModal(E('div', { 'style': 'max-height:70vh;overflow:auto' }, [
					E('table', { 'class': 'b5m-table' }, [
						E('thead', {}, E('tr', {}, ['Оператор', 'Уровень', 'Диапазон', 'EARFCN', 'PCI', 'Cell ID / TAC'].map(function(h) {
							return E('th', { 'scope': 'col' }, h);
						}).concat(E('th', { 'scope': 'col' }, E('span', { 'class': 'b5m-vh' }, 'Действие')))))
					].concat(E('tbody', {}, rows.map(function(r) {
						var opName = (r.operator || '').replace(/_/g, ' ') || (r.plmn || '—');
						var sameOp = own(r);
						var selectable = sameOp && !rows.some(function(other) {
							return !own(other) && other.pci === r.pci && other.earfcn === r.earfcn;
						});
						var sameFrequency = sameOp && myEarfcn && String(r.earfcn) === myEarfcn;
						var cls = sameOp ? (sameFrequency ? 'own' : '') : 'foreign';
						return E('tr', { 'class': cls }, [
							E('td', {}, [
								opBadge(opName),
								sameFrequency ? E('div', { 'class': 'b5m-sub', 'style': 'margin:2px 0 0' }, 'Текущая частота') : ''
							]),
							E('td', {}, sigCell(r.rsrp)),
							E('td', {}, r.band ? 'B' + r.band : '—'),
							E('td', {}, r.earfcn || '—'),
							E('td', {}, r.pci || '—'),
							E('td', {}, [scanIdentifier(r.cell, 268435455), ' / ', scanIdentifier(r.tac, 65535)]),
							E('td', {}, E('div', { 'class': 'b5m-scanacts' }, [
								E('button', {
									'class': 'b5m-cell-select', 'type': 'button',
									'title': selectable ? 'Закрепить вышку (EARFCN + PCI)' : 'Сота текущего оператора не подтверждена',
									'disabled': (selectable && r.pci) ? null : '',
									'click': ui.createHandlerFn(self, function() {
										ui.hideModal();
										return lockTo(r.earfcn, r.pci);
									})
								}, 'Выбрать')
							]))
						]);
					}))))
				]));
			}).catch(function(e) {
				scanModal(E('p', {}, 'Поиск не удался: ' + e.message));
			});
		}

		var comparison = null;
		function runRank() {
			if (comparison) {
				ui.showModal('Сравнение вышек LTE', [comparison.body, comparison.footer]);
				return;
			}
			var progress = E('p', { 'role': 'status', 'class': 'b5m-rank-status' });
			var table = E('div', { 'class': 'b5m-ranking-scroll' });
			var order = E('select', { 'class': 'cbi-input-select', change: draw }, [
				E('option', { value: 'speed' }, 'По скорости'), E('option', { value: 'stability' }, 'По стабильности')
			]);
			var controls = E('label', { 'class': 'b5m-rank-controls' }, ['Сортировка', order]);
			controls.hidden = true;
			var note = E('p', { 'class': 'b5m-sub' }, 'Три замера в каждом направлении, до 6 МиБ данных на соту. Во время переключения сот LTE может ненадолго прерываться.');
			var body = E('div', { 'class': 'b5m-tower-dialog' }, [progress, controls, table, note]);
			var close = E('button', { 'type': 'button', 'class': 'cbi-button', click: function() {
				ui.hideModal();
				if (finished) comparison = null;
			} }, 'Скрыть');
			var footer = E('div', { 'class': 'right' }, close);
			var rows = new Map(), phase = { phase: 'current' }, finished = false, warning = '', lastText;
			var state = self.cur || {};
			rows.set('current', { current: '1', earfcn: state.earfcn_est, band: state.band,
				pci: state.lock === 'cell' && state.lock_earfcn === state.earfcn_est ? state.lock_pci : null });
			comparison = { body: body, footer: footer };
			ui.showModal('Сравнение вышек LTE', [body, footer]);
			speedTTL.hidden = true;

			function update(text) {
				String(text).split('\n').forEach(function(line) {
					var parts = line.split('\t'), row = parseFirstKV(parts[0]);
					if (row.phase) {
						phase = row;
						if (row.phase === 'current')
							Object.assign(rows.get('current'), row);
					}
					if (!row.candidate && !(parts.length === 2 && row.result)) return;
					if (parts[1]) {
						try { Object.assign(row, JSON.parse(parts[1])); } catch (e) { return; }
					}
					var key = row.current ? 'current' : row.earfcn + '/' + row.pci;
					rows.set(key, Object.assign(rows.get(key) || {}, row));
				});
			}
			function measured(r) {
				return r.result === 'measured' && !r.error && (r.latency_success > 0 ||
					Number.isFinite(r.download_mbps) || Number.isFinite(r.upload_mbps));
			}
			function draw() {
				var all = Array.from(rows.values()), speed = all.filter(function(r) { return measured(r) && Number.isFinite(r.download_mbps); })
					.sort(function(a,b) { return b.download_mbps - a.download_mbps || (b.upload_mbps || 0) - (a.upload_mbps || 0); });
				var stable = all.filter(function(r) { return measured(r) && r.latency_success > 0; })
					.sort(function(a,b) { return b.latency_success - a.latency_success ||
						(a.latency_spread_ms ?? Infinity) - (b.latency_spread_ms ?? Infinity) || a.latency_ms - b.latency_ms; });
				var sorted = order.value === 'stability' ? stable : speed;
				var list = finished ? sorted.concat(all.filter(function(r) { return !sorted.includes(r); })) : all;
				var headings = ['Сота · EARFCN / PCI', 'Приём / отдача', 'Ответы · задержка / разброс', ''];
				dom.content(table, E('table', { 'class': 'b5m-table b5m-rank-table' }, [
					E('thead', {}, E('tr', {}, headings.map(function(h) { return E('th', {scope:'col'}, h || E('span', {'class':'b5m-vh'}, 'Действие')); }))),
					E('tbody', {}, list.map(function(r) {
						var active = !finished && (r.current ? phase.phase === 'current' : phase.phase === 'cell' && phase.earfcn === r.earfcn && phase.pci === r.pci);
						var selected = finished && !warning && measured(r);
						var details = [Number(r.band) > 0 ? 'B' + r.band : '', r.earfcn && r.earfcn !== '-' ? r.earfcn : '',
							r.pci != null && r.pci !== '-' ? '/ ' + r.pci : ''].filter(Boolean).join(' ');
						var place = finished && sorted.includes(r) ? (sorted.indexOf(r) + 1) + '. ' : '';
						var label = measured(r) ? (r.proof === 'lock' ? 'По привязке модема' : 'Проверено') :
							r.error === 'unstable_cell' ? 'Связь не стабилизировалась' : r.error === 'cell_changed' ? 'Сота изменилась' : r.result ? 'Нет результата' : finished ? 'Не проверено' : active ? 'Проверяем…' : 'В очереди';
						var cellAction = !finished ? null : E('button', { type:'button', 'class':'b5m-cell-select',
							disabled: selected ? null : '', click: ui.createHandlerFn(self, function() {
								ui.hideModal(); comparison = null;
								if (!r.current) return lockTo(r.earfcn, r.pci);
							})
						}, r.current ? 'Оставить' : 'Выбрать');
						return E('tr', { 'class': (active ? 'b5m-rank-active ' : '') + (measured(r) ? '' : 'b5m-rank-pending'),
							'aria-current': active ? 'step' : null }, [
							E('td', {}, [E('strong', {}, place + (r.current ? 'Текущее подключение' : details)),
								E('small', {}, (r.current && details ? details + ' · ' : '') + label)]),
							E('td', { 'data-label': 'Приём / отдача' }, [measured(r) ? formatRate(r.download_mbps) + ' / ' + formatRate(r.upload_mbps) : '—',
								r.sample_count ? E('small', {}, sampleSummary(r)) : '',
								r.upload_error ? E('small', {}, uploadMessage(r.upload_error)) : '']),
							E('td', { 'data-label': 'Ответы · задержка / разброс' }, r.latency_requests ?
								r.latency_success + '/' + r.latency_requests + ' · ' + (r.latency_ms ?? '—') + ' / ' + (r.latency_spread_ms ?? '—') + ' мс' : '—'),
							E('td', {}, cellAction ? [cellAction] : [])
						]);
					}))
				]));
				var message = finished ? (warning || 'Сравнение завершено. Исходное подключение восстановлено.') :
					phase.phase === 'restore' ? 'Восстанавливаем исходное подключение…' :
					phase.phase === 'scan' ? 'Ищем соты вашего оператора…' :
					phase.phase === 'cell' ? 'Сота ' + phase.index + ' из ' + phase.total + ' · ' +
						({return: 'ждём устойчивой связи в авторежиме', settle: 'ждём устойчивой связи на выбранной соте', measure: 'измеряем скорость'}[phase.step] || 'проверяем') + '…' :
					'Проверяем текущее подключение…';
				if (progress.textContent !== message) progress.textContent = message;
			}
			function complete(text, failed) {
				update(text);
				finished = true;
				if (failed) warning = text.split('\n').filter(function(line) {
					return line && !/^(earfcn|candidate|operator|scan)=/.test(line);
				}).join(' ') || 'Сравнение прервалось.';
				progress.classList.toggle('alert-message', !!warning);
				progress.classList.toggle('warning', !!warning);
				controls.hidden = !Array.from(rows.values()).some(measured);
				close.textContent = 'Закрыть';
				note.textContent = warning ? '' : (/^scan=cached$/m.test(text) ? 'Использован список из предыдущего поиска. ' : '') +
					'«Оставить» сохраняет исходный режим. «Выбрать» закрепляет указанную соту.';
				draw();
				if (!body.isConnected || !body.getClientRects().length) comparison = null;
			}
			draw();
			if (!state.plmn || state.eps_registered !== 'Y') {
				complete('Для сравнения подключите LTE.', true);
				return;
			}
			return ctlJob('rank', function() {
				return ctl('rank-progress').then(function(text) {
					if (text && text !== lastText) { lastText = text; update(text); draw(); }
				});
			}).then(function(text) { complete(text, false); }, function(e) { complete(e.message, true); });
		}

		function towerButton(name, caption, symbol, style, click) {
			return E('button', { type: 'button', 'class': 'cbi-button ' + style,
				'aria-label': name, title: name, disabled: canWrite ? null : '', click: click }, [icon(symbol), E('span', { 'class': 'b5m-caption' }, caption)]);
		}

		var towerCard = card('Вышки',
			'Сначала измеряется текущее подключение, затем по очереди проверяются соты вашего оператора. До 6 МиБ на замер. Во время переключения LTE может прерываться.', [
			E('div', { 'class': 'b5m-tower-facts' }, [
				tile('Несущая', T.towerband), tile('EARFCN', T.towerearfcn), lockState
			])
		], [
			towerButton('Поиск вышек', ['Поиск', E('span', { 'class': 'b5m-wide-caption' }, ' вышек')], 'search', 'cbi-button-action', ui.createHandlerFn(this, runScan)),
			towerButton('Подбор лучшей вышки', 'Подбор', 'rank', '', runRank),
			towerButton('Сброс привязки', 'Сброс', 'reset', 'cbi-button-reset', ui.createHandlerFn(this, unlock))
		], 'tower');

		towerCard.id = 'b535-tower-search';

		function inlineNumber(label, input, unit) {
			return E('label', { 'class': 'b5m-inline-row' }, [
				E('span', {}, label),
				E('span', { 'class': 'b5m-inline-input' }, [
					input, E('span', { 'class': 'b5m-inline-unit', 'aria-hidden': 'true' }, unit || '')
				])
			]);
		}

		var ttlInput = E('input', { 'aria-label': 'TTL', 'type': 'number', 'min': '0', 'max': '255',
			'class': 'cbi-input-text', 'value': data[6] || '0' });
		var ttlState = E('small', { 'class': 'b5m-ttl-state', 'role': 'status' });
		function showTTL(value) {
			appliedTTL = value;
			ttlState.textContent = value === null ? 'Режим недоступен' :
				+value > 0 ? 'Задан TTL ' + value : 'Системный TTL';
		}
		showTTL(data[6]);
		var ttlButton = E('button', { 'class': 'cbi-button cbi-button-apply', 'disabled': data[6] === null ? '' : null,
				'click': ui.createHandlerFn(this, function() {
					var value = ttlInput.value;
					if (!/^(0|[1-9][0-9]{0,2})$/.test(value) || Number(value) > 255)
						return ui.addNotification(null, E('p', {}, 'Введите целое число от 0 до 255.'), 'warning');
					return fs.exec('/usr/libexec/b535-lte-ttl', [value]).then(function(r) {
						if (r.code !== 0) throw new Error((r.stderr || '').trim() || ('код ' + r.code));
						showTTL(value);
						ui.addNotification(null, E('p', {}, 'Настройка TTL применена.'), 'info');
					}).catch(function(e) { ui.addNotification(null, E('p', {}, e.message), 'danger'); });
				}) }, 'Применить');
		var ttlCard = card('TTL для LTE',
			'Исходящий TTL для IPv4-пакетов роутера и клиентов на мобильном интерфейсе. 0 — системное значение, 1–255 — заданный TTL.', [
			E('div', { 'class': 'b5m-ttl-controls' }, [ttlInput, ttlButton])
		], null, 'ttl', ttlState);
		ttlCard.classList.add('b5m-ttl');
		ttlInput.disabled = data[6] === null;

		/* ---------- watchdog ---------- */
		var wd = data[5], wdf = {
			en: E('input', { 'type': 'checkbox', 'role': 'switch' }),
			search: E('input', { 'class': 'cbi-input-text', 'type': 'number', 'min': '0', 'max': '60' }),
			reboot: E('input', { 'class': 'cbi-input-text', 'type': 'number', 'min': '0', 'max': '240' }),
			max: E('input', { 'class': 'cbi-input-text', 'type': 'number', 'min': '1', 'max': '10' })
		};
		var wdConnection = E('strong', { 'class': 'b5m-wd-status' });
		var wdCounter = E('small');
		var wdState = E('div', { 'class': 'b5m-setting-state', 'role': 'status' }, [wdConnection, wdCounter]);
		function wdShowState(state, label, detail) {
			wdConnection.dataset.state = state;
			wdConnection.textContent = label;
			wdCounter.textContent = detail;
		}
		function wdFill(k) {
			wdf.en.checked = k.enabled !== '0';
			wdf.search.value = k.search_min || '4';
			wdf.reboot.value = k.reboot_min || '12';
			wdf.max.value = k.max_reboots || '2';
			var n = +k.autoreboots || 0, sec = +k.nosvc_sec || 0, txt;
			if (k.state === 'ok') txt = 'Модем в сети';
			else if (k.state === 'nosvc' || k.state === 'off')
				txt = k.was_registered === '1' ? 'Нет сети · ' + Math.floor(sec / 60) + ' мин' : 'Ожидание первой регистрации';
			else txt = 'Состояние пока неизвестно';
			wdShowState(k.state || '', txt, 'Автоперезагрузки подряд: ' + n);
			wdReset.style.display = n > 0 ? '' : 'none';
		}
		function wdToggle() {
			[wdf.search, wdf.reboot, wdf.max].forEach(function(x) { x.disabled = !wdf.en.checked || !wd; });
		}
		wdf.en.addEventListener('change', wdToggle);
		var wdReset = E('button', { 'class': 'cbi-button cbi-button-reset', 'style': 'display:none',
			'click': ui.createHandlerFn(this, function() {
				return fs.exec('/usr/libexec/b535-watchdog-ctl', ['reset']).then(function(r) {
					if (r.code !== 0) throw new Error('код ' + r.code);
					return wdReload();
				}).catch(function(e) { ui.addNotification(null, E('p', {}, 'Не удалось: ' + e.message), 'danger'); });
			}) }, 'Обнулить счётчик');
		function wdReload() {
			return fs.exec('/usr/libexec/b535-watchdog-status', []).then(function(r) {
				if (r.code !== 0) throw new Error('код ' + r.code);
				wdFill(kvAll(r.stdout || ''));
			}).catch(function(e) { wdShowState('', 'Ошибка чтения состояния', e.message); });
		}
		var wdCard = card('Сторож связи',
			'Следит за мобильной сетью. Если модем был в сети и потерял её: через заданное время ' +
			'модем повторяет поиск сети. Вторая попытка выполняется через такой же интервал. ' +
			'Роутер перезагрузится только после обеих попыток, следующей проверки связи и истечения заданного времени. ' +
			'Ограничение перезагрузок подряд защищает от бесконечного цикла (например, когда вышка выключена); ' +
			'счётчик сбрасывается после 30 минут нормальной работы. Без SIM-карты сторож ничего не делает. ' +
			'Переподключение при потере IP работает всегда.', [
			E('label', { 'class': 'b5m-wd-toggle' }, [
				E('span', {}, 'Автовосстановление связи'),
				wdf.en, E('span', { 'class': 'b5m-wd-switch', 'aria-hidden': 'true' })
			]),
			wdState,
			E('div', { 'class': 'b5m-inline-form' }, [
				inlineNumber('Поиск сети через', wdf.search, 'мин'),
				inlineNumber('Перезагрузка через', wdf.reboot, 'мин'),
				inlineNumber('Лимит перезагрузок', wdf.max)
			]),
			E('p', { 'class': 'b5m-form-hint' }, '0 минут отключает соответствующее действие.')
		], [
			E('button', {
				'class': 'cbi-button cbi-button-apply', 'disabled': wd ? null : '',
				'click': ui.createHandlerFn(this, function() {
					var v = [wdf.search.value, wdf.reboot.value, wdf.max.value].map(function(x) {
						return /^\s*\d{1,3}\s*$/.test(x) ? parseInt(x, 10) : NaN;
					});
					var a = [wdf.en.checked ? '1' : '0', String(v[0]), String(v[1]), String(v[2])];
					if (isNaN(v[0]) || isNaN(v[1]) || isNaN(v[2]) || v[0] > 60 || v[1] > 240 || v[2] < 1 || v[2] > 10)
						return ui.addNotification(null, E('p', {}, 'Допустимо: поиск 0–60 мин, перезагрузка 0–240 мин, перезагрузок 1–10.'), 'warning');
					if (wdf.en.checked && v[1] > 0 && v[0] === 0)
						return ui.addNotification(null, E('p', {}, 'Для автоперезагрузки задайте интервал поиска сети.'), 'warning');
					if (+a[1] && +a[2] && +a[2] <= +a[1])
						return ui.addNotification(null, E('p', {}, 'Перезагрузка должна быть позже поиска сети.'), 'warning');
					return fs.exec('/usr/libexec/b535-watchdog-ctl', ['set'].concat(a)).then(function(r) {
						if (r.code !== 0) throw new Error((r.stderr || '').trim() || ('код ' + r.code));
						ui.addNotification(null, E('p', {}, 'Настройки сторожа сохранены (действуют сразу).'), 'info');
						return wdReload();
					}).catch(function(e) { ui.addNotification(null, E('p', {}, 'Не удалось: ' + e.message), 'danger'); });
				})
			}, 'Сохранить'),
			wdReset
		], 'guard');
		wdCard.classList.add('b5m-guard');
		if (wd) wdFill(wd);
		else wdShowState('', 'Сторож недоступен', '');
		wdf.en.disabled = !wd;
		wdToggle();

		var note = canWrite ? '' : E('div', { 'class': 'b5m-note' }, [
			E('b', {}, 'Управление модемом пока недоступно: '),
			'диапазоны, вышки и APN заработают после установки модуля управления модемом.'
		]);

		var node = E('div', { 'class': 'b5m' }, [
			E('style', {}, CSS),
			E('h2', {}, 'Мобильная сеть'),
			note,
			E('div', { 'class': 'b5m-top' }, [signalCard, speedCard, connCard, towerCard]),
			E('div', { 'class': 'b5m-bot' }, [E('div', { 'class': 'b5m-stack' }, [bandCard, ttlCard]), apnCard, wdCard])
		]);

		chipRefresh();
		update(st);
		updateSignal(st);
		poll.add(function() {
			return readStatus().then(update, function(e) { update({ _error: e.message }); });
		}, 3);
		poll.add(refreshSignal, 3);

		if (window.location.hash === '#b535-tower-search')
			window.requestAnimationFrame(function() { towerCard.scrollIntoView(); });

		/* preview helper: ?scan=1 opens tower modal (for screenshots) */
		if (typeof location !== 'undefined' && /(?:\?|&)scan=1(?:&|$)/.test(location.search || ''))
			Promise.resolve().then(runScan);

		return node;
	}
});
