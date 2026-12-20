# OpenWrt 4.14 для Huawei B535-232a SP12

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
