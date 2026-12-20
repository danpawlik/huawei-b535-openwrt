# OpenWrt 4.14 для Huawei B535-232a SP12

## English

OpenWrt 4.14 for the Huawei B535-232a with stock SP12 firmware and kernel 4.14.280+. The [r4 release and Windows installer](https://github.com/boomboz001-cmyk/huawei-b535-openwrt/releases/tag/r4) contain the installation guide, ZIP checksum and verification status.

### r4 sources

- [kernel/](kernel/) — Linux 4.14 tree, board configuration and r4 build configuration. Linux license terms are in [COPYING](kernel/linux-4.14/COPYING).
- [lte/](lte/) — ltev41ro and b535_wwan modules, LCACELLQRY handling, RX diagnostics and tests.
- [openwrt/](openwrt/) — text files of the root filesystem, settings, LuCI and service scripts.
- [windows/](windows/) — WinForms GUI, Python installer engine, USB driver setup files and tools.
- [linux/](linux/) — terminal Linux installer (Python) and udev rule; it reuses the same installer engine and firmware package as the Windows kit.
- [release-tools/](release-tools/) — image build scripts, packaging scripts and the r4 manifest.

The release build scripts were saved from the working tree and may need path and input adjustments. Prebuilt binary components are distributed in the release ZIP. Sources for third-party binary components that are not present in the working tree are not included here.

### Linux installation

You need the Linux kit: `b535-installer.py`, `engine/` and `firmware/` (built by `release-tools/mk-linux.py` from prepared `engine/` and `release/`).

1. Install the Python dependencies:
   ```
   python3 -m venv .venv
   .venv/bin/pip install paramiko pyusb libusb-package
   ```
2. Grant access to the router USB devices (or run the installer as root):
   ```
   sudo cp 99-b535.rules /etc/udev/rules.d/
   sudo udevadm control --reload-rules && sudo udevadm trigger
   ```
3. Configure PC Ethernet to 192.168.8.100/24 without a gateway:
   ```
   sudo ip link set <iface> up
   sudo ip addr add 192.168.8.100/24 dev <iface>
   ```
4. Connect the router by USB and Ethernet, then run `.venv/bin/python b535-installer.py`.
5. Choose "1) Prepare router": short BOOT, power on the router and release BOOT when prompted by the installer.
6. Choose "2) Install OpenWrt": a backup is made first (full or minimal), then the firmware is written.
7. When finished, power off for 5 seconds, power on (do not short BOOT) and wait ~2 minutes. LuCI: http://192.168.8.1/ , root without password, Wi-Fi: 12345678.

Full details are in [linux/README-EN.txt](linux/README-EN.txt). The Windows WinUSB driver is not needed on Linux.

> Note: the Linux version has not been tested on a device yet; hardware testing is planned soon.

[Релиз r4 и Windows-установщик](https://github.com/boomboz001-cmyk/huawei-b535-openwrt/releases/tag/r4)

Профиль установки — Huawei B535-232a со штатной прошивкой SP12 и ядром 4.14.280+. Инструкция, контрольная сумма ZIP и статус проверок опубликованы на странице релиза.

## Исходники r4

- [kernel/](kernel/) — дерево Linux 4.14, конфигурация платы и конфигурация сборки r4. Условия Linux указаны в [COPYING](kernel/linux-4.14/COPYING).
- [lte/](lte/) — модули ltev41ro и b535_wwan, обработка LCACELLQRY, диагностика RX и тесты.
- [openwrt/](openwrt/) — текстовые файлы корневой системы, настройки, LuCI и служебные скрипты.
- [windows/](windows/) — WinForms, Python-движок установщика, файлы установки USB-драйверов и утилиты.
- [linux/](linux/) — консольный установщик для Linux (Python) и правило udev; использует тот же движок и пакет прошивки, что и Windows-комплект.
- [release-tools/](release-tools/) — скрипты сборки образа, упаковки и манифест r4.

Скрипты релизной сборки сохранены из рабочего дерева и могут требовать адаптации путей и подготовленных входных файлов. Готовые бинарные компоненты поставляются в ZIP релиза. Исходники сторонних бинарных компонентов, отсутствующие в рабочем дереве, здесь не представлены.

## Установка из Linux

Понадобится Linux-комплект: `b535-installer.py`, каталоги `engine/` и `firmware/` (собирается скриптом `release-tools/mk-linux.py` из подготовленных `engine/` и `release/`).

1. Установите зависимости Python:
   ```
   python3 -m venv .venv
   .venv/bin/pip install paramiko pyusb libusb-package
   ```
2. Разрешите доступ к USB роутера (или запускайте установщик от root):
   ```
   sudo cp 99-b535.rules /etc/udev/rules.d/
   sudo udevadm control --reload-rules && sudo udevadm trigger
   ```
3. Настройте Ethernet ПК на 192.168.8.100/24 без шлюза:
   ```
   sudo ip link set <iface> up
   sudo ip addr add 192.168.8.100/24 dev <iface>
   ```
4. Подключите роутер по USB и Ethernet и запустите `.venv/bin/python b535-installer.py`.
5. Выберите «1) Prepare router»: замкните BOOT, включите роутер и отпустите BOOT по подсказке установщика.
6. Выберите «2) Install OpenWrt»: сначала выполняется бэкап (полный или минимальный), затем запись прошивки.
7. После завершения выключите питание на 5 секунд, включите (BOOT не замыкать) и подождите ~2 минуты. LuCI: http://192.168.8.1/ , root без пароля, Wi-Fi: 12345678.

Подробная инструкция — в [linux/README-EN.txt](linux/README-EN.txt). Windows-драйвер WinUSB в Linux не нужен.

> Примечание: Linux-версия установщика ещё не проверена на устройстве; проверка на реальном роутере запланирована в ближайшее время.

