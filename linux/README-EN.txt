Huawei B535-232a SP12 - OpenWrt 4.14, Linux, r4 (09.12.2026)

WHAT THIS IS
This terminal installer installs OpenWrt 4.14 on a Huawei B535-232a with stock SP12
firmware (or updates an existing installation). The Huawei kernel, bootloaders,
modem and NV data are not changed. Installation is always clean: OpenWrt settings
are created from scratch.
After installation: LuCI http://192.168.8.1/ , root without password. Wi-Fi password: 12345678.

It reuses the same Python engine and firmware package as the Windows kit. There is
no graphical window and no Windows driver step: USB access uses libusb.

REQUIREMENTS (Linux PC)
- Python 3 with paramiko, pyusb and libusb-package:
    python3 -m venv .venv
    .venv/bin/pip install paramiko pyusb libusb-package
  (System packages are fine too if they provide all three modules.)
- USB access for user 12d1:1443 and 12d1:36dd. Install the included udev rule:
    sudo cp 99-b535.rules /etc/udev/rules.d/99-b535.rules
    sudo udevadm control --reload-rules && sudo udevadm trigger
  then reconnect the router. Alternatively run the installer as root.
- Kernel modules option/cdc_acm are detached automatically by the installer.

PREPARATION (once)
1. Unpack the whole kit into an empty folder on the PC.
2. Close/remove ModemManager or other Huawei modem tools that poll the router
   during boot and interrupt it.
3. Ethernet: PC LAN port -> router LAN port. Set PC address 192.168.8.100/24
   without a gateway, for example:
     sudo ip link set <iface> up
     sudo ip addr add 192.168.8.100/24 dev <iface>
   Remove it afterwards with: sudo ip addr del 192.168.8.100/24 dev <iface>
4. USB: router USB -> PC. If the port fails to enumerate, try a USB hub or
   another USB port.

INSTALLATION
Run:  .venv/bin/python b535-installer.py
(or python3 b535-installer.py with system packages)
1. Choose "1) Prepare router". Short BOOT and power on the router, then confirm
   in the terminal. When the router is found in ROM mode, release BOOT and press
   Enter. The installer loads the router into RAM service mode and checks it.
2. Choose "2) Install OpenWrt". A backup is made first, then firmware is written.
   - normal backup: whole 256 MB NAND + replaced files              ~15-20 min
   - minimal backup: only oeminfo, webui and replaced files        ~3-4 min
     (type RISK to confirm; kernel/modem/NV are not backed up)
   - firmware write                                                ~3-4 min
3. After "Done": power off the router for 5 s, power on (do not short BOOT)
   and wait ~2 min. Stock firmware runs for ~45 s, then OpenWrt starts.

BACKUPS
Stored in the backup folder next to the installer:
  backup/<date_time>_<session>/
  (nand-backup - NAND partitions, private-managed - replaced files, install log)
Keep this folder. Without a full backup the kernel, modem, NV (IMEI, calibration)
and bootloaders are not saved; the installer does not touch them, but if damaged
they can only be restored with the official -sec.BIN firmware over USB.

RESTORE
"1) Prepare router" -> "3) Restore from backup" -> choose this router's backup
folder -> confirm -> power cycle the router.

IF SOMETHING FAILS
The terminal shows the stage and reason. Do not remove power while writing. If
OpenWrt does not start, the router remains on stock firmware (rescue SSH :2222).
The last engine error is saved in B535-last-error.txt next to the installer.

VERIFICATION STATUS
Installation from stock and r3->r3 from Linux was verified earlier using the
r3 Linux CLI driver. The r4 Linux installer reuses the same engine and USB path
but this interactive terminal front-end has NOT been tested on hardware yet.
Report any issues. The full r4 installation from Windows has also not yet been
verified on a device.
