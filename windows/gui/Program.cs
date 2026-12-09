using System;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace B535Installer
{
    static class Program
    {
        [STAThread]
        static void Main()
        {
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            Application.Run(new MainForm());
        }
    }

    sealed class MainForm : Form
    {
        readonly string root = AppContext.BaseDirectory;
        string Manifest => Path.Combine(root, "firmware", "manifest.json");
        string Python => Path.Combine(root, "runtime", "python.exe");
        string Ui => Path.Combine(root, "engine", "native_ui.py");
        string ErrorFile => Path.Combine(root, "B535-last-error.txt");
        string BackupRoot => Path.Combine(root, "backup");

        readonly Label status = new Label();
        readonly Label timer = new Label();
        readonly ProgressBar bar = new ProgressBar();
        readonly TextBox log = new TextBox();
        readonly Button prepare = new Button();
        readonly Button install = new Button();
        readonly Button restore = new Button();
        readonly Button openBackup = new Button();
        readonly Button verifyFirmware = new Button();
        readonly CheckBox noBackup = new CheckBox();
        readonly System.Windows.Forms.Timer tick = new System.Windows.Forms.Timer();

        string session;            // 32-hex session of the current RAM session
        bool kitOk, routerReady;
        DateTime started; string runningWhat = ""; int expectSeconds;

        public MainForm()
        {
            Text = "Huawei B535-232a — OpenWrt";
            Font = new Font("Segoe UI", 10f);
            AutoScaleMode = AutoScaleMode.Dpi;
            ClientSize = new Size(720, 490);
            MinimumSize = new Size(560, 400);
            StartPosition = FormStartPosition.CenterScreen;
            BackColor = Color.FromArgb(243, 246, 250);

            var layout = new TableLayoutPanel
            {
                Dock = DockStyle.Fill, Padding = new Padding(14), ColumnCount = 1, RowCount = 6
            };
            layout.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
            for (int i = 0; i < 5; i++) layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            layout.RowStyles.Add(new RowStyle(SizeType.Percent, 100));
            Controls.Add(layout);

            layout.Controls.Add(new Label
            {
                Text = "Установка OpenWrt",
                Dock = DockStyle.Fill, AutoSize = true, Font = new Font(Font.FontFamily, 16, FontStyle.Bold)
            }, 0, 0);
            layout.Controls.Add(new Label
            {
                AutoSize = true, Dock = DockStyle.Fill, Margin = new Padding(3, 4, 3, 10),
                ForeColor = Color.FromArgb(66, 83, 105),
                Text = "Подключите роутер по USB и Ethernet. Для Ethernet задайте 192.168.8.100/24 без шлюза."
            }, 0, 1);

            var buttons = new TableLayoutPanel
            {
                Dock = DockStyle.Fill, AutoSize = true, ColumnCount = 2, RowCount = 3,
                Margin = new Padding(0)
            };
            buttons.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 50));
            buttons.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 50));
            for (int i = 0; i < 3; i++) buttons.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            Setup(prepare, "Подготовить роутер", async (s, e) => await Prepare());
            Setup(install, "Установить OpenWrt", async (s, e) => await Install());
            Setup(restore, "Восстановить из бэкапа", async (s, e) => await Restore());
            Setup(openBackup, "Открыть папку бэкапов", (s, e) =>
            {
                try
                {
                    Directory.CreateDirectory(BackupRoot);
                    Process.Start(new ProcessStartInfo(BackupRoot) { UseShellExecute = true });
                }
                catch (Exception ex) { Log("Не удалось открыть папку бэкапов: " + ex.Message); }
            });
            buttons.Controls.Add(prepare, 0, 0); buttons.Controls.Add(install, 1, 0);
            buttons.Controls.Add(restore, 0, 1); buttons.Controls.Add(openBackup, 1, 1);
            Setup(verifyFirmware, "Проверить файл прошивки…", async (s, e) => await VerifyFirmware());
            buttons.Controls.Add(verifyFirmware, 0, 2);
            buttons.SetColumnSpan(verifyFirmware, 2);
            layout.Controls.Add(buttons, 0, 2);

            noBackup.Text = "Сохранить только минимальную копию для отката";
            noBackup.AutoSize = true; noBackup.Margin = new Padding(3, 5, 3, 9);
            layout.Controls.Add(noBackup, 0, 3);

            var statusPanel = new TableLayoutPanel { Dock = DockStyle.Fill, AutoSize = true, ColumnCount = 1, RowCount = 3 };
            statusPanel.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
            status.Dock = DockStyle.Fill; status.AutoSize = true; status.Font = new Font(Font, FontStyle.Bold);
            bar.Dock = DockStyle.Fill; bar.Height = 8; bar.Style = ProgressBarStyle.Blocks;
            timer.Dock = DockStyle.Fill; timer.AutoSize = true; timer.ForeColor = Color.DimGray;
            statusPanel.Controls.Add(status, 0, 0); statusPanel.Controls.Add(bar, 0, 1);
            statusPanel.Controls.Add(timer, 0, 2); layout.Controls.Add(statusPanel, 0, 4);

            log.Multiline = true; log.ReadOnly = true; log.ScrollBars = ScrollBars.Vertical; log.Dock = DockStyle.Fill;
            log.Font = new Font("Consolas", 9.5f); log.BackColor = Color.White;
            layout.Controls.Add(log, 0, 5);

            tick.Interval = 1000;
            tick.Tick += (s, e) =>
            {
                var el = DateTime.Now - started;
                timer.Text = $"{runningWhat}: прошло {el:m\\:ss}" + (expectSeconds > 0 ? $" из ~{Math.Max(1, expectSeconds / 60)} мин" : "");
                if (expectSeconds > 0) bar.Value = Math.Min(100, (int)(el.TotalSeconds * 100 / expectSeconds));
            };
            Shown += async (s, e) => await CheckKit();
            FormClosing += (s, e) =>
            {
                if (tick.Enabled && MessageBox.Show(this, "Операция ещё выполняется. Закрыть окно? Сам процесс не прерывается — не выключайте питание роутера.",
                    "Идёт операция", MessageBoxButtons.YesNo, MessageBoxIcon.Warning) != DialogResult.Yes) e.Cancel = true;
            };
            UpdateButtons();
        }

        static void Setup(Button b, string text, EventHandler h)
        {
            b.Text = text;
            b.Dock = DockStyle.Fill;
            b.AutoSize = true;
            b.MinimumSize = new Size(0, 34);
            b.Margin = new Padding(3, 3, 3, 4);
            b.Click += h;
        }

        void Log(string text)
        {
            log.AppendText($"[{DateTime.Now:HH:mm:ss}] {text}\r\n");
        }

        void SetStatus(string text, Color color) { status.Text = text; status.ForeColor = color; }

        void UpdateButtons()
        {
            bool busy = tick.Enabled;
            prepare.Enabled = !busy && kitOk;
            install.Enabled = !busy && kitOk && routerReady;
            restore.Enabled = !busy && kitOk && routerReady;
            noBackup.Enabled = !busy && kitOk;
            verifyFirmware.Enabled = !busy;
        }

        void Begin(string what, int expect)
        {
            runningWhat = what; expectSeconds = expect; started = DateTime.Now;
            bar.Value = 0; tick.Start(); UpdateButtons();
            SetStatus(what + "…", Color.DarkBlue);
            try { File.Delete(ErrorFile); } catch { }
        }

        void End()
        {
            tick.Stop(); bar.Value = 0; timer.Text = ""; UpdateButtons();
        }

        string LastError()
        {
            try { return File.Exists(ErrorFile) ? File.ReadAllText(ErrorFile).Trim() : null; } catch { return null; }
        }

        static string NewSession()
        {
            var b = RandomNumberGenerator.GetBytes(16);
            return string.Concat(b.Select(x => x.ToString("x2")));
        }

        static readonly System.Collections.Generic.Dictionary<string, string> StageText = new()
        {
            ["rom_found"] = "Роутер найден в режиме USB-загрузки (ROM).",
            ["rom_upload"] = "Загружаю загрузчик в ROM…",
            ["fastboot_found"] = "Загрузчик fastboot работает.",
            ["ram_image"] = "Отправляю образ сервисной системы в RAM…",
            ["waiting_lan"] = "Жду Ethernet 192.168.8.100 до роутера (до 3 мин)…",
            ["lan_up"] = "Сеть до роутера есть, подключаюсь к сервисному сеансу…",
        };

        // Runs engine/native_ui.py with one JSON request; returns the final result object.
        async Task<JsonElement?> Run(object request, Action<JsonElement> onEvent = null)
        {
            try { return await RunBackend(request, onEvent); }
            catch (Exception ex) when (ex is IOException or System.ComponentModel.Win32Exception or InvalidOperationException)
            {
                Log("Ошибка запуска или обмена с установщиком: " + ex.Message);
                return null;
            }
        }

        async Task<JsonElement?> RunBackend(object request, Action<JsonElement> onEvent)
        {
            var psi = new ProcessStartInfo(Python, $"\"{Ui}\"")
            {
                WorkingDirectory = root, UseShellExecute = false, CreateNoWindow = true,
                RedirectStandardInput = true, RedirectStandardOutput = true, RedirectStandardError = true,
                StandardOutputEncoding = Encoding.UTF8,
            };
            using var p = Process.Start(psi);
            await p.StandardInput.WriteLineAsync(JsonSerializer.Serialize(request));
            p.StandardInput.Close();
            var diagnostic = p.StandardError.ReadToEndAsync();
            JsonElement? result = null;
            string line;
            while ((line = await p.StandardOutput.ReadLineAsync()) != null)
            {
                JsonElement ev;
                try { using var doc = JsonDocument.Parse(line); ev = doc.RootElement.Clone(); } catch (JsonException) { continue; }
                if (ev.ValueKind != JsonValueKind.Object) continue;
                var kind = ev.TryGetProperty("event", out var k) && k.ValueKind == JsonValueKind.String ? k.GetString() : null;
                if (kind == "result" && ev.TryGetProperty("result", out var r) && r.ValueKind == JsonValueKind.Object) result = r.Clone();
                else onEvent?.Invoke(ev);
            }
            await p.WaitForExitAsync();
            string stderr = await diagnostic;
            if (p.ExitCode != 0 || result == null)
            {
                Log($"Модуль завершился с кодом {p.ExitCode}." + (stderr.Length > 0 ? " Получено сообщение об ошибке." : ""));
                return result != null && !Ok(result) ? result : null;
            }
            return result;
        }

        static bool Ok(JsonElement? r) => r.HasValue && r.Value.TryGetProperty("ok", out var o) && o.ValueKind == JsonValueKind.True;
        static bool Flag(JsonElement? r, string name) => r.HasValue && r.Value.TryGetProperty(name, out var o) && o.ValueKind == JsonValueKind.True;

        void Fail(string what, JsonElement? r)
        {
            var reason = LastError();
            var code = r.HasValue && r.Value.TryGetProperty("code", out var c) && c.ValueKind == JsonValueKind.String ? c.GetString() : "нет ответа";
            Log($"{what}: ошибка ({code}).{(reason != null ? " Причина: " + reason : "")}");
            SetStatus($"{what}: ошибка", Color.Firebrick);
        }

        async Task CheckKit()
        {
            if (!File.Exists(Manifest) || !File.Exists(Python) || !File.Exists(Ui))
            {
                SetStatus("Комплект рядом с программой не найден", Color.DimGray);
                Log("Офлайн-проверка файла прошивки доступна. Для операций с роутером откройте программу из распакованного комплекта.");
                return;
            }
            Begin("Проверка комплекта", 20);
            var r = await Run(new { mode = "OfflineCheck", manifest = Manifest });
            End();
            kitOk = Ok(r) && Flag(r, "core_validation_passed");
            if (kitOk) { SetStatus("Комплект проверен. Подготовьте роутер.", Color.DarkGreen); Log("Комплект прошивки и программы проверен."); }
            else Fail("Проверка комплекта", r);
            UpdateButtons();
        }

        async Task VerifyFirmware()
        {
            using var dialog = new OpenFileDialog
            {
                Title = "Выберите manifest.json из папки firmware",
                Filter = "Манифест прошивки (manifest.json)|manifest.json|JSON (*.json)|*.json",
                CheckFileExists = true
            };
            if (dialog.ShowDialog(this) != DialogResult.OK) return;

            Begin("Проверка SHA-256", 0);
            bar.Style = ProgressBarStyle.Marquee;
            try
            {
                var manifestPath = dialog.FileName;
                string release = await Task.Run(() =>
                {
                    using var manifest = File.OpenRead(manifestPath);
                    using var doc = JsonDocument.Parse(manifest);
                    return FirmwareIntegrity.Verify(doc.RootElement,
                        Path.Combine(Path.GetDirectoryName(manifestPath), "payload.tar.gz"));
                });
                SetStatus("Контрольная сумма совпадает", Color.DarkGreen);
                Log($"Прошивка {release}: SHA-256 файла payload.tar.gz совпадает с манифестом.");
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException)
            {
                SetStatus("Проверка прошивки не прошла", Color.Firebrick);
                Log(ex.Message);
            }
            finally
            {
                bar.Style = ProgressBarStyle.Blocks;
                End();
            }
        }

        async Task Prepare()
        {
            routerReady = false;
            session = NewSession();
            Begin("Подготовка роутера", 180);
            Log("Подготовка: ищу роутер в режиме USB-загрузки или fastboot…");
            var r = await Run(new { mode = "USBPrepare", manifest = Manifest, session_id = session }, ev =>
            {
                var kind = ev.GetProperty("event").GetString();
                if (kind == "stage" && ev.TryGetProperty("stage", out var st) && StageText.TryGetValue(st.GetString(), out var t))
                    BeginInvoke(() => Log(t));
                else if (kind == "boot_release_required")
                    BeginInvoke(() =>
                    {
                        Log("Роутер найден в ROM. Ожидаю отпускание BOOT.");
                        MessageBox.Show(this, "Роутер найден в режиме USB-загрузки.\n\nОтпустите контакт BOOT и нажмите OK.",
                            "BOOT", MessageBoxButtons.OK, MessageBoxIcon.Information);
                        var dir = Directory.GetDirectories(BackupRoot, "*_" + session).FirstOrDefault();
                        if (dir != null) { File.WriteAllText(Path.Combine(dir, "boot-released"), ""); Log("BOOT отпущен, продолжаю."); }
                        else Log("Не найдена папка сеанса — перезапустите подготовку.");
                    });
            });
            End();
            if (!Ok(r)) { Fail("Подготовка роутера", r); return; }
            Log("Сервисный сеанс в RAM готов. Проверяю роутер…");
            Begin("Проверка роутера", 30);
            r = await Run(new { mode = "NativePreflight", manifest = Manifest, session_id = session });
            End();
            if (!Ok(r)) { Fail("Проверка роутера", r); return; }
            routerReady = true;
            SetStatus("Роутер готов. Можно устанавливать.", Color.DarkGreen);
            Log("Роутер проверен: это поддерживаемый B535-232a, флеш ещё не менялся.");
            UpdateButtons();
        }

        async Task Install()
        {
            bool minimal = noBackup.Checked;
            if (minimal && MessageBox.Show(this,
                    "Установить без полного бэкапа?\n\nБудет сохранена только минимальная копия (oeminfo, webui и заменяемые файлы) — " +
                    "её хватает для отката установки, но ядро, модем и NV (IMEI, калибровки) не сохраняются.\n\nВы уверены?",
                    "Вы уверены?", MessageBoxButtons.YesNo, MessageBoxIcon.Warning, MessageBoxDefaultButton.Button2) != DialogResult.Yes)
                return;
            Begin(minimal ? "Минимальный бэкап" : "Полный бэкап NAND", minimal ? 240 : 1200);
            Log(minimal ? "Минимальный бэкап (~3–4 мин)…" : "Полный бэкап NAND 256 МБ (~15–20 мин)…");
            var r = await Run(new { mode = "BackUp", manifest = Manifest, session_id = session, minimal_backup = minimal });
            End();
            if (!Ok(r) || !Flag(r, "can_install")) { Fail("Бэкап", r); return; }
            Log("Бэкап сохранён и проверен: папка backup рядом с программой.");
            Begin("Установка", 240);
            Log("Записываю прошивку (~3–4 мин). Не выключайте питание.");
            r = await Run(new { mode = "Install", manifest = Manifest, session_id = session });
            End();
            if (!Ok(r) || !Flag(r, "activated")) { Fail("Установка", r); return; }
            routerReady = false; UpdateButtons();
            SetStatus("Готово! Перезапустите питание роутера.", Color.DarkGreen);
            Log("Файлы записаны и проверены чтением.");
            Log("Отключите питание роутера на 5 с (BOOT не замыкать), включите и подождите ~2 мин.");
            Log("OpenWrt: http://192.168.8.1/ , root без пароля.");
            MessageBox.Show(this, "Прошивка установлена.\n\nОтключите питание роутера на 5 секунд, включите (BOOT не замыкать) и подождите ~2 минуты.\n\nOpenWrt: http://192.168.8.1/",
                "Готово", MessageBoxButtons.OK, MessageBoxIcon.Information);
        }

        async Task Restore()
        {
            Directory.CreateDirectory(BackupRoot);
            using var dlg = new FolderBrowserDialog { Description = "Выберите папку бэкапа (backup\\дата_…), сделанного для этого роутера", InitialDirectory = BackupRoot, UseDescriptionForTitle = true };
            if (dlg.ShowDialog(this) != DialogResult.OK) return;
            var name = Path.GetFileName(dlg.SelectedPath.TrimEnd('\\'));
            var token = name.Length >= 32 ? name[^32..] : "";
            if (!System.Text.RegularExpressions.Regex.IsMatch(token, "^[0-9a-f]{32}$") || token == session)
            { MessageBox.Show(this, "Это не папка бэкапа программы (или текущий сеанс).", "Восстановление", MessageBoxButtons.OK, MessageBoxIcon.Error); return; }
            if (MessageBox.Show(this, $"Вернуть роутер к состоянию из бэкапа\n{name}?\n\nВсё, что меняла установка, будет возвращено.", "Вы уверены?",
                    MessageBoxButtons.YesNo, MessageBoxIcon.Warning, MessageBoxDefaultButton.Button2) != DialogResult.Yes) return;
            Begin("Проверка бэкапа", 60);
            var r = await Run(new { mode = "NativePreflight", manifest = Manifest, session_id = session, restore_source_id = token });
            End();
            if (!Ok(r) || !Flag(r, "can_restore")) { Fail("Проверка бэкапа", r); return; }
            Begin("Восстановление", 300);
            Log("Восстанавливаю (~3–5 мин). Не выключайте питание.");
            r = await Run(new { mode = "Restore", manifest = Manifest, session_id = session });
            End();
            if (!Ok(r)) { Fail("Восстановление", r); return; }
            routerReady = false; UpdateButtons();
            SetStatus("Восстановлено. Перезапустите питание роутера.", Color.DarkGreen);
            Log("Восстановление завершено. Отключите питание на 5 с и включите.");
        }
    }
}
