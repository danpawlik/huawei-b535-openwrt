'use strict';
'require view';
'require rpc';
'require request';
'require ui';
'require dom';

var callStatus = rpc.declare({ object: 'b535kernel', method: 'status', expect: { '': {} } });
var callInspect = rpc.declare({ object: 'b535kernel', method: 'inspect', expect: { '': {} } });
var callCommit = rpc.declare({ object: 'b535kernel', method: 'commit', expect: { '': {} } });
var callRollback = rpc.declare({ object: 'b535kernel', method: 'rollback', expect: { '': {} } });
var callJob = rpc.declare({ object: 'b535kernel', method: 'job', expect: { '': {} } });
var callCheck = rpc.declare({ object: 'b535kernel', method: 'check', expect: { '': {} } });

var STATE = { 'new': 'новый', 'replace': 'заменить', 'same': 'без изменений' };
var LEVEL = { ok: ['✓', 'green'], warn: ['!', '#c80'], err: ['✗', '#c00'] };

/* launch readiness table from "check" (stock markers, hash lists, launch image, services) */
function checkView(c) {
	if (!c || !c.ok)
		return E('p', {}, 'Проверка недоступна: ' + ((c && c.error) || 'нет ответа'));
	var rows = (c.checks || []).map(function(k) {
		var l = LEVEL[k.level] || ['?', ''];
		return E('tr', { 'class': 'tr' }, [
			E('td', { 'class': 'td', 'style': 'width:2em;font-weight:bold;color:' + l[1] }, l[0]),
			E('td', { 'class': 'td' }, k.name),
			E('td', { 'class': 'td' }, k.detail)
		]);
	});
	return E('div', {}, [
		E('p', {}, E('b', { 'style': 'color:' + (c.ready ? 'green' : '#c00') },
			c.ready ? 'Следующая холодная загрузка запустит OpenWrt.' : 'Есть ошибки: следующая загрузка может остаться на стоке.')),
		E('table', { 'class': 'table' }, rows)
	]);
}

function sleep(ms) { return new Promise(function(r) { setTimeout(r, ms); }); }

/* start a background job and wait for its result (rpcd cuts calls after 30 s) */
async function runJob(start, progress) {
	var r = await start();
	if (!r.ok) throw new Error(r.error || 'Не удалось начать');
	for (var i = 0; i < 300; i++) {
		await sleep(2000);
		var j = await callJob();
		if (j.state === 'running') { if (j.log) progress(j.log); continue; }
		if (j.state === 'done') return j.message;
		throw new Error(j.message || 'Операция не удалась');
	}
	throw new Error('Операция идёт слишком долго — обновите страницу позже');
}

return view.extend({
	load: function() {
		return Promise.all([ callStatus(), L.resolveDefault(callCheck(), { ok: false, error: 'нужна перезагрузка rpcd' }) ]);
	},
	render: function(data) {
		var s = data[0];
		var checkBox = E('div', {}, checkView(data[1]));
		var checkButton = E('button', { 'class': 'btn cbi-button' }, 'Проверить ещё раз');
		function refreshCheck() {
			checkButton.disabled = true;
			dom.content(checkBox, E('p', { 'class': 'spinning' }, 'Проверяю…'));
			return L.resolveDefault(callCheck(), { ok: false, error: 'нет ответа' }).then(function(c) {
				dom.content(checkBox, checkView(c));
			}).finally(function() { checkButton.disabled = false; });
		}
		checkButton.addEventListener('click', refreshCheck);
		var feedback = E('p', {}, s.busy ? 'Идёт установка… обновите страницу через минуту.' : '');
		var details = E('div', {});
		var input = E('input', { type: 'file', accept: '.b535k,.tar.gz,.tgz,.bin,.img,application/octet-stream' });
		var uploadButton = E('button', { 'class': 'btn cbi-button-action' }, 'Загрузить и проверить');
		var commitButton = E('button', { 'class': 'btn cbi-button-positive', 'disabled': '' }, 'Установить');
		var rollbackButton = E('button', { 'class': 'btn cbi-button-negative' }, 'Вернуть прежнее');
		rollbackButton.disabled = !s.backup;

		function showPack(p) {
			var rows = (p.files || []).map(function(f) {
				return E('tr', { 'class': 'tr' }, [
					E('td', { 'class': 'td' }, f.path),
					E('td', { 'class': 'td' }, STATE[f.state] || f.state),
					E('td', { 'class': 'td right' }, (f.size < 1024 ? f.size + ' Б' : Math.round(f.size / 1024) + ' КБ'))
				]);
			});
			var changes = (p.files || []).filter(function(f) { return f.state !== 'same'; }).length;
			dom.content(details, [
				E('p', {}, [
					E('b', {}, (p.kind === 'pack' ? 'Пакет' : 'Ядро') + (p.name ? ' «' + p.name + '»' : '') + ': '),
					p.release + ' #' + p.build + (p.enable ? ', включит службы: ' + p.enable : '') +
					(changes ? '' : ' — всё уже установлено')
				]),
				E('table', { 'class': 'table' }, [
					E('tr', { 'class': 'tr table-titles' }, [
						E('th', { 'class': 'th' }, 'Куда'), E('th', { 'class': 'th' }, 'Действие'), E('th', { 'class': 'th right' }, 'Размер')
					])
				].concat(rows))
			]);
		}

		uploadButton.addEventListener('click', function() {
			if (!input.files || !input.files[0]) {
				feedback.textContent = 'Сначала выберите пакет .b535k или zImage.';
				return;
			}
			uploadButton.disabled = true; commitButton.disabled = true;
			dom.content(details, []);
			feedback.textContent = 'Загружаю файл…';
			var data = new FormData();
			data.append('sessionid', L.env.sessionid);
			data.append('filename', '/tmp/b535-kernel-upload');
			data.append('filedata', input.files[0]);
			request.post(L.env.cgi_base + '/cgi-upload', data, { timeout: 0 }).then(function(res) {
				var reply = res.json();
				if (!reply || reply.failure)
					throw new Error(reply && reply.message ? reply.message : 'Загрузка отклонена');
				feedback.textContent = 'Проверяю пакет…';
				return callInspect();
			}).then(function(p) {
				if (!p.ok) throw new Error(p.error || 'Пакет не прошёл проверку');
				showPack(p);
				feedback.textContent = 'Пакет проверен. Нажмите «Установить».';
				commitButton.disabled = false;
			}).catch(function(e) {
				feedback.textContent = 'Ошибка: ' + (e.message || String(e));
			}).finally(function() {
				uploadButton.disabled = false;
			});
		});

		commitButton.addEventListener('click', async function() {
			commitButton.disabled = true; uploadButton.disabled = true; rollbackButton.disabled = true;
			feedback.textContent = 'Устанавливаю…';
			try {
				feedback.textContent = await runJob(callCommit, function(l) { feedback.textContent = l; });
				rollbackButton.disabled = false;
				refreshCheck();
			} catch (e) {
				feedback.textContent = 'Ошибка: ' + (e.message || String(e));
				commitButton.disabled = false;
			}
			uploadButton.disabled = false;
		});

		rollbackButton.addEventListener('click', async function() {
			if (!confirm('Вернуть ядро и файлы, какими они были до последней установки?')) return;
			commitButton.disabled = true; rollbackButton.disabled = true;
			feedback.textContent = 'Возвращаю…';
			try {
				feedback.textContent = await runJob(callRollback, function(l) { feedback.textContent = l; });
				var st = await callStatus();
				rollbackButton.disabled = !st.backup;
				refreshCheck();
			} catch (e) {
				feedback.textContent = 'Ошибка: ' + (e.message || String(e));
				rollbackButton.disabled = false;
			}
		});

		return E('div', {}, [
			E('h2', {}, 'Обновить ядро'),
			E('p', {}, 'Загрузите пакет ядра (.b535k: ядро, модули и файлы вместе) или отдельный zImage. ' +
				'Перед установкой всё проверяется, прежнее состояние сохраняется для отката. Новое ядро начнёт работать после холодной перезагрузки.'),
			E('div', { 'class': 'cbi-section' }, [
				E('h3', {}, 'Сейчас'),
				E('p', {}, 'Работает: ' + (s.running || '—')),
				E('p', {}, 'В образе запуска: ' + (s.build > 0 ? 'сборка #' + s.build + (s.pinned ? '' : ' (не разрешена для Wi-Fi/LTE!)') : '—')),
				E('p', { 'class': 'cbi-help' }, 'zImage sha256: ' + (s.sha256 || '—') + ' · свободно на флеше: ' + Math.round((s.free_kb || 0) / 1024) + ' МБ' +
					(s.backup ? ' · резервная копия: ' + s.backup : ''))
			]),
			E('div', { 'class': 'cbi-section' }, [
				E('h3', {}, 'Готовность к следующему запуску'),
				E('p', { 'class': 'cbi-help' }, 'Отметки автозапуска стока (enabled, disabled, pending), суммы файлов, которые сток проверяет перед запуском, образ запуска, служба подтверждения, init-скрипты и разовые настройки. После установки и отката проверка запускается сама и исправляет безопасное: снимает зависшую отметку pending, включает нужные службы.'),
				checkBox,
				E('p', {}, checkButton)
			]),
			E('div', { 'class': 'cbi-section' }, [
				E('h3', {}, 'Установка'),
				input,
				E('p', {}, [uploadButton, ' ', commitButton, ' ', rollbackButton]),
				feedback,
				details
			])
		]);
	},
	handleSaveApply: null,
	handleSave: null,
	handleReset: null
});
