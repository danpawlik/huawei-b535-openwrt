'use strict';
'require view';
'require dom';
'require poll';
'require fs';
'require ui';
'require uci';
'require form';

/*
 * Wireless overview for the resident Hi1151 access points (netifd driver
 * b535_hisi).  Layout and interaction follow the stock
 * view/network/wireless.js: overview table with radio header rows and
 * network rows, Enable/Disable and Edit buttons, tabbed modal with
 * Device Configuration and Interface Configuration, associated stations.
 *
 * All configuration goes through the LuCI UCI session (staged changes,
 * Save & Apply with rollback).  Live state comes from the read-only helper
 * /usr/libexec/b535-radio-status.
 */

const STATUS_HELPER = '/usr/libexec/b535-radio-status';
const isReadonlyView = !L.hasViewPermission();

/* Fixed hardware layout: one AP per radio. */
const RADIOS = [
	{ dev: 'radio0', net: 'default_radio0', iface: 'wlan0', band: '2g', label: '2.4 GHz' },
	{ dev: 'radio1', net: 'default_radio1', iface: 'wlan5', band: '5g', label: '5 GHz' }
];

const CHANNELS = {
	'2g': [ '1', '2', '3', '4', '5', '6', '7', '8', '9', '10', '11', '12', '13' ],
	'5g': [ '36', '40', '44', '48', '149', '153', '157', '161', '165' ]
};

const HTMODES = {
	'2g': [ 'HT20', 'HT40' ],
	'5g': [ 'HT20', 'HT40', 'VHT20', 'VHT40', 'VHT80' ]
};

/* Widths allowed on channel 165 of the 5 GHz band. */
const NARROW_ONLY_CHANNEL = '165';
const NARROW_MODES = [ 'HT20', 'VHT20' ];

function radioByDev(name) {
	return RADIOS.filter(r => r.dev === name)[0] || null;
}

function radioByNet(name) {
	return RADIOS.filter(r => r.net === name)[0] || null;
}

function htmodeWidth(mode) {
	const m = /(\d+)$/.exec(mode || '');
	return m ? m[1] : null;
}

function chan2freq(band, ch) {
	ch = +ch;
	if (!ch)
		return null;
	return (band === '2g') ? (2407 + 5 * ch) / 1000 : (5000 + 5 * ch) / 1000;
}

function fetchStatus() {
	return fs.exec(STATUS_HELPER, []).then(res => {
		if (res.code !== 0)
			return null;
		try {
			return JSON.parse(res.stdout);
		}
		catch (e) {
			return null;
		}
	}).catch(() => null);
}

function liveFor(live, dev) {
	const radios = (live && Array.isArray(live.radios)) ? live.radios : [];
	return radios.filter(r => r.radio === dev)[0] || null;
}

function count_changes(section_id) {
	const changes = ui.changes.changes?.wireless;

	if (!Array.isArray(changes))
		return 0;

	return changes.reduce((count, [, id]) => count + (id === section_id), 0);
}

function is_disabled(net) {
	const r = radioByNet(net);

	return (uci.get('wireless', net, 'disabled') == '1') ||
		(r != null && uci.get('wireless', r.dev, 'disabled') == '1');
}

function bestSignal(info) {
	let best = null;

	((info && info.stations) || []).forEach(sta => {
		if (typeof sta.signal === 'number' && sta.signal < 0 && (best === null || sta.signal > best))
			best = sta.signal;
	});

	return best;
}

function render_radio_badge(r, info) {
	const up = info && !info.disabled && info.state === 'ENABLED';

	return E('span', { 'class': 'ifacebadge' }, [
		E('img', { 'src': L.resource('icons/wifi%s.svg').format(up ? '' : '_disabled') }),
		' ', r.dev
	]);
}

function render_signal_badge(signalPercent, signalValue, wrap) {
	let icon = L.resource('icons/signal-075-100.svg');
	let title, value;

	switch (true) {
	case (signalPercent < 0):
		icon = L.resource('icons/signal-none.svg');
		break;
	case (signalPercent == 0):
		icon = L.resource('icons/signal-000-000.svg');
		break;
	case (signalPercent < 25):
		icon = L.resource('icons/signal-000-025.svg');
		break;
	case (signalPercent < 50):
		icon = L.resource('icons/signal-025-050.svg');
		break;
	case (signalPercent < 75):
		icon = L.resource('icons/signal-050-075.svg');
		break;
	}

	if (signalValue) {
		value = `${signalValue}\xa0${_('dBm')}`;
		title = `${_('Signal')} ${signalValue} ${_('dBm')}`;
	}
	else if (signalPercent > -1) {
		value = `---\xa0${_('dBm')}`;
		title = _('No client associated');
	}
	else {
		value = E('em', {}, E('small', {}, [ _('disabled') ]));
		title = _('Interface is disabled');
	}

	return E('div', { 'class': wrap ? 'center' : 'ifacebadge', 'title': title, 'data-signal': signalValue }, [
		E('img', { 'src': icon }),
		E('span', {}, [ wrap ? E('br') : ' ', value ])
	]);
}

function render_network_badge(r, info) {
	const off = is_disabled(r.net) || !info || info.disabled;
	const sig = bestSignal(info);

	return render_signal_badge(off ? -1 : (sig === null ? 0 : Math.min(Math.max((sig + 110) / 70 * 100, 1), 100)), sig, false);
}

function render_radio_status(r, info) {
	const node = E('div', [
		E('big', {}, E('strong', {}, '%s %s'.format(r.label, _('Wireless Controller')))),
		E('div')
	]);

	if (info && !info.disabled && info.state === 'ENABLED') {
		const freq = chan2freq(r.band, info.channel);

		L.itemlist(node.lastElementChild, [
			_('Channel'), `${info.channel || '?'} (${freq || '?'} ${_('GHz')})`,
			_('Width'), info.htmode || _('driver default')
		], ' | ');
	}
	else
		node.lastElementChild.appendChild(E('em', _('Device is not active')));

	return node;
}

function encryptionLabel(enc) {
	return (enc === 'none') ? _('None') : 'WPA2 PSK (CCMP)';
}

function render_network_status(r, info) {
	const disabled = is_disabled(r.net);
	const active = info && !info.disabled && info.state === 'ENABLED' && !disabled;
	const changecount = count_changes(r.net) + count_changes(r.dev);
	let status_text = null;

	if (changecount)
		status_text = E('a', { href: '#', click: L.bind(ui.changes.displayChanges, ui.changes) },
			_('Interface has %d pending changes').format(changecount));
	else if (!active)
		status_text = E('em', disabled ? _('Wireless is disabled') : _('Device is not active'));

	const ssid = changecount ? uci.get('wireless', r.net, 'ssid') : ((info && info.ssid) || uci.get('wireless', r.net, 'ssid'));

	return L.itemlist(E('div'), [
		_('SSID'), ssid ?? '?',
		_('Mode'), _('Master'),
		_('Encryption'), (!changecount && active) ? encryptionLabel(info.encryption) : null,
		_('Clients'), (!changecount && active) ? String(info.clients ?? 0) : null,
		'', status_text
	], [ ' | ', E('br') ]);
}

function render_modal_status(node, r, info) {
	const disabled = is_disabled(r.net);
	const active = info && !info.disabled && info.state === 'ENABLED' && !disabled;

	if (node == null)
		node = E('span', { 'class': 'ifacebadge large', 'data-network': r.net }, [ E('small'), E('span') ]);

	const sig = bestSignal(info);
	const freq = active ? chan2freq(r.band, info.channel) : null;

	dom.content(node.firstElementChild, render_signal_badge(
		(disabled || !active) ? -1 : (sig === null ? 0 : Math.min(Math.max((sig + 110) / 70 * 100, 1), 100)), sig, true));

	L.itemlist(node.lastElementChild, [
		_('Mode'), _('Master'),
		_('SSID'), (info && info.ssid) || uci.get('wireless', r.net, 'ssid') || '?',
		_('Encryption'), active ? encryptionLabel(info.encryption) : null,
		_('Channel'), active ? `${info.channel} (${freq} ${_('GHz')})` : null,
		_('Width'), active ? (info.htmode || _('driver default')) : null,
		_('Clients'), active ? String(info.clients ?? 0) : null
	], [ ' | ', E('br'), ' | ', E('br'), ' | ' ]);

	if (!active)
		dom.append(node.lastElementChild, E('em', disabled ? _('Wireless is disabled') : _('Device is not active')));

	return node;
}

/*
 * Enable/disable a network.  Mirrors the stock helper but applies with
 * rollback protection (checked apply) instead of an unchecked apply.
 */
function network_updown(id, map, ev) {
	const radio = uci.get('wireless', id, 'device');
	const disabled = is_disabled(id);

	if (disabled) {
		uci.unset('wireless', id, 'disabled');
		uci.unset('wireless', radio, 'disabled');
	}
	else {
		uci.set('wireless', id, 'disabled', '1');

		let all_networks_disabled = true;

		uci.sections('wireless', 'wifi-iface').forEach(wifi_iface => {
			if (wifi_iface.device == radio && wifi_iface.disabled != '1')
				all_networks_disabled = false;
		});

		if (all_networks_disabled)
			uci.set('wireless', radio, 'disabled', '1');
	}

	return map.save().then(function() {
		ui.changes.apply(true);
	});
}

return view.extend({
	load: function() {
		return Promise.all([
			uci.load('wireless'),
			fetchStatus()
		]);
	},

	poll_status: function(map, live) {
		this.live = live;

		RADIOS.forEach(r => {
			const info = liveFor(live, r.dev);

			[ r.dev, r.net ].forEach(sid => {
				const row = map.querySelector('.cbi-section-table-row[data-sid="%s"]'.format(sid));

				if (!row)
					return;

				const badge = row.querySelector('[data-name="_badge"]');
				const stat = row.querySelector('[data-name="_stat"]');
				const radio = (sid === r.dev);

				if (badge)
					dom.content(badge, E('div', { 'class': 'center' },
						radio ? render_radio_badge(r, info) : render_network_badge(r, info)));

				if (stat)
					dom.content(stat, radio ? render_radio_status(r, info) : render_network_status(r, info));

				const btn = row.querySelector('button.enable-disable');

				if (btn) {
					const off = is_disabled(r.net);

					btn.firstChild.data = off ? _('Enable') : _('Disable');
					btn.title = off ? _('Enable this network') : _('Disable this network');
				}
			});
		});

		const modalStatus = document.querySelector('.cbi-modal [data-name="_wifistat_modal"] .ifacebadge.large');

		if (modalStatus) {
			const r = radioByNet(modalStatus.getAttribute('data-network'));

			if (r)
				render_modal_status(modalStatus, r, liveFor(live, r.dev));
		}

		this.fill_stations(live);
	},

	fill_stations: function(live) {
		const table = this.stationTable;

		if (!table)
			return;

		const rows = [];

		RADIOS.forEach(r => {
			const info = liveFor(live, r.dev);

			((info && info.stations) || []).forEach(sta => {
				const sig = (typeof sta.signal === 'number' && sta.signal < 0) ? sta.signal : null;

				rows.push([
					E('span', { 'class': 'ifacebadge', 'data-ifname': r.iface, 'data-ssid': info.ssid }, [
						E('img', { 'src': L.resource('icons/wifi.svg'), 'title': r.label }),
						E('span', [ ' %h '.format(info.ssid || r.net), E('small', `(${r.iface})`) ])
					]),
					sta.mac || '?',
					render_signal_badge(sig === null ? 0 : Math.min(Math.max((sig + 110) / 70 * 100, 1), 100), sig),
					'%1024.2mB'.format(sta.rx_bytes || 0),
					'%1024.2mB'.format(sta.tx_bytes || 0)
				]);
			});
		});

		cbi_update_table(table, rows, E('em', _('No information available')));
	},

	render: function(data) {
		const self = this;
		let m, s, o;

		this.live = data[1];

		const present = RADIOS.filter(r =>
			uci.get('wireless', r.dev) != null && uci.get('wireless', r.net) != null);

		if (!present.length)
			return E('div', { 'class': 'cbi-section' }, E('em', _('No wireless hardware found')));

		m = new form.Map('wireless');

		s = m.section(form.GridSection, 'wifi-device', _('Wireless Overview'));
		s.anonymous = true;
		s.addremove = false;

		/* radio header row followed by its network row, as in the stock page */
		s.cfgsections = function() {
			const rv = [];

			present.forEach(r => {
				rv.push(r.dev);
				rv.push(r.net);
			});

			return rv;
		};

		s.modaltitle = function(section_id) {
			const r = radioByNet(section_id);

			return r ? '%s (%s)'.format(uci.get('wireless', section_id, 'ssid') || r.net, r.label) : _('Edit wireless network');
		};

		s.renderRowActions = function(section_id) {
			const r = radioByNet(section_id);
			let btns = [];

			if (r) {
				const off = is_disabled(section_id);

				btns = [
					E('button', {
						'class': 'cbi-button cbi-button-neutral enable-disable',
						'title': off ? _('Enable this network') : _('Disable this network'),
						'click': ui.createHandlerFn(this, network_updown, section_id, this.map),
						'disabled': isReadonlyView || null
					}, off ? _('Enable') : _('Disable')),
					E('button', {
						'class': 'cbi-button cbi-button-action important',
						'title': _('Edit this network'),
						'click': ui.createHandlerFn(this, 'renderMoreOptionsModal', section_id),
						'disabled': isReadonlyView || null
					}, _('Edit'))
				];
			}

			return E('td', { 'class': 'td middle cbi-section-actions' }, E('div', btns));
		};

		s.addModalOptions = function(ms) {
			const r = radioByNet(ms.section);
			const dev = r.dev;
			const toggleOff = is_disabled(r.net);
			const curChannel = uci.get('wireless', dev, 'channel');
			const curHtmode = uci.get('wireless', dev, 'htmode');
			let ss, o;

			/* ---- Device Configuration ---- */
			o = ms.option(form.SectionValue, '_device', form.NamedSection, dev, 'wifi-device', _('Device Configuration'));
			o.modalonly = true;

			ss = o.subsection;
			ss.tab('general', _('General Setup'));

			o = ss.taboption('general', form.DummyValue, '_wifistat_modal', _('Status'));
			o.cfgvalue = function() {
				return render_modal_status(null, r, liveFor(self.live, dev));
			};
			o.write = function() {};
			o.remove = function() {};

			o = ss.taboption('general', form.Button, '_toggle',
				toggleOff ? _('Wireless network is disabled') : _('Wireless network is enabled'));
			o.inputstyle = toggleOff ? 'apply' : 'reset';
			o.inputtitle = toggleOff ? _('Enable') : _('Disable');
			o.onclick = ui.createHandlerFn(ms, network_updown, ms.section, ms.map);

			o = ss.taboption('general', form.ListValue, 'channel', _('Channel'));
			CHANNELS[r.band].forEach(c => {
				o.value(c, '%s (%s %s)'.format(c, chan2freq(r.band, c), _('GHz')));
			});
			if (curChannel != null && CHANNELS[r.band].indexOf(curChannel) < 0)
				o.value(curChannel, '%s (%s)'.format(curChannel, _('unsupported')));
			o.rmempty = false;
			o.validate = function(section_id, value) {
				return (CHANNELS[r.band].indexOf(value) >= 0) ? true : _('Unsupported channel');
			};
			o.onchange = function(ev, section_id) {
				const w = this.section.getOption('htmode');

				if (w)
					w.triggerValidation(section_id);
			};

			o = ss.taboption('general', form.ListValue, 'htmode', _('Width'));
			o.value('', _('driver default'));
			HTMODES[r.band].forEach(h => {
				o.value(h, '%s (%s MHz)'.format(h, htmodeWidth(h)));
			});
			o.rmempty = true;
			o.validate = function(section_id, value) {
				const ch = this.section.formvalue(section_id, 'channel');

				if (value !== '' && HTMODES[r.band].indexOf(value) < 0)
					return _('Unsupported channel width');

				if (r.band === '5g' && ch === NARROW_ONLY_CHANNEL && NARROW_MODES.indexOf(value) < 0) {
					/* keep an existing unset baseline untouched */
					if (value === '' && curChannel === NARROW_ONLY_CHANNEL && !curHtmode)
						return true;

					return _('Channel %s supports 20 MHz only').format(NARROW_ONLY_CHANNEL);
				}

				return true;
			};

			/* ---- Interface Configuration ---- */
			o = ms.option(form.SectionValue, '_iface', form.NamedSection, r.net, 'wifi-iface', _('Interface Configuration'));
			o.modalonly = true;

			ss = o.subsection;
			ss.tab('general', _('General Setup'));
			ss.tab('encryption', _('Wireless Security'));

			o = ss.taboption('general', form.DummyValue, 'mode', _('Mode'));
			o.cfgvalue = function() { return _('Access Point'); };
			o.write = function() {};
			o.remove = function() {};

			o = ss.taboption('general', form.Value, 'ssid', _('<abbr title="Extended Service Set Identifier">ESSID</abbr>'));
			o.rmempty = false;
			o.datatype = 'maxlength(32)';
			o.validate = function(section_id, value) {
				if (value != null && value !== '' && new TextEncoder().encode(value).length > 32)
					return _('The SSID must not be longer than 32 bytes');

				return true;
			};

			o = ss.taboption('general', form.DummyValue, 'network', _('Network'));
			o.cfgvalue = function(section_id) {
				return L.toArray(uci.get('wireless', section_id, 'network')).join(' ');
			};
			o.write = function() {};
			o.remove = function() {};

			o = ss.taboption('encryption', form.ListValue, 'encryption', _('Encryption'));
			o.value('psk2', '%s (%s)'.format('WPA2-PSK', _('strong security')));
			o.value('none', '%s (%s)'.format(_('No Encryption'), _('open network')));
			o.rmempty = false;

			o = ss.taboption('encryption', form.DummyValue, '_cipher', _('Cipher'));
			o.depends('encryption', 'psk2');
			o.cfgvalue = function() { return _('Force CCMP (AES)'); };
			o.write = function() {};
			o.remove = function() {};

			o = ss.taboption('encryption', form.Value, 'key', _('Key'));
			o.depends('encryption', 'psk2');
			o.datatype = 'wpakey';
			o.rmempty = false;
			o.password = true;
		};

		/* overview table cells */
		o = s.option(form.DummyValue, '_badge');
		o.modalonly = false;
		o.textvalue = function(section_id) {
			const r = radioByDev(section_id) || radioByNet(section_id);
			const info = liveFor(self.live, r.dev);
			const isRadio = (section_id === r.dev);

			return E('div', { 'class': 'center' },
				isRadio ? render_radio_badge(r, info) : render_network_badge(r, info));
		};

		o = s.option(form.DummyValue, '_stat');
		o.modalonly = false;
		o.textvalue = function(section_id) {
			const r = radioByDev(section_id) || radioByNet(section_id);
			const info = liveFor(self.live, r.dev);

			return (section_id === r.dev) ? render_radio_status(r, info) : render_network_status(r, info);
		};

		const extra = uci.get('wireless', 'b535_extra');
		if (extra && extra.device === 'radio1' && extra.ifname === 'wlan5extra') {
			const section = m.section(form.NamedSection, 'b535_extra', 'wifi-iface',
				_('Additional 5 GHz access point'),
				_('Uses the main 5 GHz radio channel and Wi-Fi network. WPA2-PSK with CCMP.'));
			section.addremove = false;

			const disabled = section.option(form.Flag, 'disabled', _('Disable additional access point'));
			disabled.default = '1';
			disabled.rmempty = false;

			const ssid = section.option(form.Value, 'ssid', _('SSID'));
			ssid.rmempty = false;
			ssid.validate = function(id, value) {
				return !!value && new TextEncoder().encode(value).length <= 32 && !/[\x00-\x1f\x7f]/.test(value)
					|| _('Enter an SSID of 1 to 32 bytes without control characters');
			};

			const key = section.option(form.Value, 'key', _('WPA2 password'));
			key.password = true;
			key.rmempty = false;
			key.depends('disabled', '0');
			key.validate = function(id, value) {
				return /^[\x20-\x7e]{8,63}$/.test(value || '')
					|| _('Enter 8 to 63 printable ASCII characters');
			};
		}

		return m.render().then(L.bind(function(nodes) {
			poll.add(L.bind(function() {
				if (document.hidden)
					return Promise.resolve();

				return fetchStatus().then(L.bind(function(live) {
					if (live)
						this.poll_status(nodes, live);
				}, this));
			}, this), 5);

			const table = E('table', { 'class': 'table assoclist', 'id': 'wifi_assoclist_table' }, [
				E('tr', { 'class': 'tr table-titles' }, [
					E('th', { 'class': 'th nowrap' }, _('Network')),
					E('th', { 'class': 'th hide-xs' }, _('MAC address')),
					E('th', { 'class': 'th' }, _('Signal')),
					E('th', { 'class': 'th' }, _('RX')),
					E('th', { 'class': 'th' }, _('TX'))
				])
			]);

			this.stationTable = table;
			this.fill_stations(this.live);

			return E([
				nodes,
				E('div', { 'class': 'cbi-section' }, [
					E('h3', _('Associated Stations')),
					table
				])
			]);
		}, this));
	},

	handleReset: null
});
