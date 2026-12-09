"""Profile-bound initial format / byte-exact original WEBUI rollback.

The raw helper is confined to original native WEBUI25, all 136 blocks must be
healthy. No bootloader, kernel, NV, or modem partition is writable here.
"""
import hashlib
import json
import os
import shlex
from pathlib import Path
import native_file_release as n

TOOL_SHA256 = '4985651fd6d54407500a58d58e12baf6cb1628511f92fe5ddf077227ba0d6e7b'
WEBUI_SIZE = 0x1100000
WEBUI_OFFSET = 232259584
TOOL_REMOTE = '/run/b535-engine-tools-v1/webui25'


def canonical_map_bytes():
    return ('dev:    size   erasesize  name\n' + ''.join(
        'mtd%d: %08x 00020000 "%s"\n' % (r['index'], r['size'], r['name'])
        for r in n.bundled_layout())).encode('ascii')


def assets_ready():
    try:
        path = n._plain_pc(n.BUNDLE_ENGINE / 'runtime-tools' / 'webui25-arm')
        return n._sha256(path.read_bytes()) == TOOL_SHA256
    except (OSError, n.ReleaseError):
        return False


def original_backup(raw_dir):
    raw_dir = n._plain_pc(Path(raw_dir), directory=True)
    verifier = n.backup_validation()
    manifest_path = n._plain_pc(raw_dir / verifier.MANIFEST)
    document = json.loads(manifest_path.read_text())
    verifier.verify_manifest_files(document, raw_dir, n.bundled_layout())
    entry = next(r for r in document['partitions'] if r['index'] == 25)
    if entry['name'] != 'webui' or entry['offset'] != WEBUI_OFFSET or entry['size'] != WEBUI_SIZE or entry.get('bad_block_offsets') != []:
        raise n.ReleaseError('Factory mode requires the exact original native WEBUI25 backup and zero bad blocks')
    return document, entry, n._plain_pc(raw_dir / entry['file']), n._sha256(manifest_path.read_bytes())


def receipt_for_backup(raw_dir, job, state='factory-prepared'):
    document, entry, source, root29 = original_backup(raw_dir)
    oem = next(r['sha256'] for r in document['partitions'] if r['name'] == 'oeminfo')
    tx = n._sha256(job.encode('ascii'))
    map_sha = n._sha256(canonical_map_bytes())
    if state not in ('factory-prepared', 'factory-format-started'):
        raise n.ReleaseError('Unsupported factory receipt state')
    text = ('webui25-native-original29-v1\noem=%s\nmap=%s\noffset=%d\nroot29=%s\noriginal25=%s\ntransaction=%s\nstate=%s\n' %
            (oem, map_sha, WEBUI_OFFSET, root29, entry['sha256'], tx, state))
    return {'bytes': text.encode('ascii'), 'sha256': n._sha256(text.encode('ascii')), 'oem': oem,
            'map_sha256': map_sha, 'root29_sha256': root29, 'original25_sha256': entry['sha256'],
            'transaction': tx, 'source': source}


class Transaction:
    def __init__(self, backend, report_dir, raw_dir, journal):
        self.backend = backend
        self.report_dir = Path(report_dir)
        self.raw_dir = Path(raw_dir)
        self.journal = journal
        self.job = journal['job']
        self.source_remote = n._stage_root('/online', self.job) + '/original-webui25.bin'
        self.receipt_remote = '/run/b535-engine-tools-v1/factory-' + self.job + '.receipt'

    def _checkpoint(self):
        n._checkpoint(self.backend, self.report_dir, self.journal)

    def _prepare_tool(self):
        data = n._plain_pc(n.BUNDLE_ENGINE / 'runtime-tools' / 'webui25-arm').read_bytes()
        if n._sha256(data) != TOOL_SHA256:
            raise n.ReleaseError('Native factory helper asset hash mismatch')
        self.backend.write_file(TOOL_REMOTE, data, 0o700)
        if self.backend.read_bytes(TOOL_REMOTE) != data:
            raise n.ReleaseError('Native factory helper transport readback mismatch')

    def _prepare_source(self, receipt):
        parent = n._stage_root('/online', self.job)
        if self.backend.stat(parent) is None:
            self.backend.mkdir(parent, 0o700)
        current = self.backend.stat(self.source_remote)
        if current is not None and current.get('type') == 'file' and current.get('size') == WEBUI_SIZE and current.get('sha256') == receipt['original25_sha256']:
            return
        if current is not None:
            self.backend.remove_staging(self.source_remote, self.job)
        if self.backend.free_bytes('/online') < WEBUI_SIZE + n.FREE_MARGIN:
            raise n.ReleaseError('Insufficient ONLINE space to stage the independently verified full WEBUI backup')
        data = receipt['source'].read_bytes()
        if len(data) != WEBUI_SIZE or n._sha256(data) != receipt['original25_sha256']:
            raise n.ReleaseError('Original WEBUI backup changed before upload')
        self.backend.write_file(self.source_remote, data, 0o600)
        if n._sha256(self.backend.read_bytes(self.source_remote)) != receipt['original25_sha256']:
            raise n.ReleaseError('Original WEBUI source transport readback mismatch')
        n._sync(self.backend)

    def _raw_sha(self):
        result = self.backend._run('/run/b535-read-nand --hash-only 25', timeout=180)
        lines = (result.stdout + result.stderr).decode(errors='replace').splitlines()
        metadata = [json.loads(x.split('=', 1)[1]) for x in lines if x.startswith('B535_BACKUP_META=')]
        if result.returncode or len(metadata) != 1:
            raise n.ReleaseError('Cannot read native WEBUI preimage identity')
        row = metadata[0]
        if row.get('index') != 25 or row.get('name') != 'webui' or row.get('offset') != WEBUI_OFFSET or row.get('size') != WEBUI_SIZE or row.get('failed_delta') != 0 or row.get('bad_block_offsets') != [] or not n.HEX64.fullmatch(row.get('sha256', '')):
            raise n.ReleaseError('Native WEBUI identity/ECC/bad-block check failed')
        return row['sha256']

    def _receipt(self, state):
        receipt = receipt_for_backup(self.raw_dir, self.job, state)
        if receipt['oem'] != self.journal['binding']['oeminfo_sha256']:
            raise n.ReleaseError('Factory receipt OEM identity differs from the verified device')
        self.backend.write_file(self.receipt_remote, receipt['bytes'], 0o600)
        if self.backend.read_bytes(self.receipt_remote) != receipt['bytes']:
            raise n.ReleaseError('Factory receipt transport readback mismatch')
        return receipt

    def check(self):
        self._prepare_tool()
        receipt = self._receipt('factory-prepared')
        args = [TOOL_REMOTE, '--check', self.receipt_remote, receipt['sha256'], receipt['oem'], receipt['map_sha256']]
        result = self.backend._run(' '.join(shlex.quote(x) for x in args), timeout=180)
        if result.returncode or b'WEBUI25_CHECK_PASS' not in result.stdout:
            raise n.ReleaseError('Native factory helper rejected the original device map or zero-bad-block condition')
        return receipt

    def _unmount(self):
        result = self.backend._run('''set -eu
if awk '$2 == "/run/b535-webui-concat" {yes=1} END {exit !yes}' /proc/mounts; then umount /run/b535-webui-concat; fi
if awk '$2 == "/app/webroot" {yes=1} END {exit !yes}' /proc/mounts; then
 if awk '$2 == "/app/webroot" && $4 ~ /(^|,)rw(,|$)/ {yes=1} END {exit !yes}' /proc/mounts; then exit 4; fi
 umount /app/webroot
fi
''', timeout=90)
        if result.returncode:
            raise n.ReleaseError('Target WebUI views could not be safely unmounted before the raw operation')

    def _apply(self, mode, receipt, preimage):
        nonce = os.urandom(6).hex()
        remote_log = n._stage_root('/online', self.job) + '/factory-' + nonce + '.journal'
        consent = ('FORMAT_SELECTED_WEBUI25:' if mode == '--format-selected' else 'ROLLBACK_FACTORY_WEBUI25:') + receipt['transaction'] + ':' + receipt['root29_sha256']
        args = [TOOL_REMOTE, mode, self.receipt_remote, receipt['sha256'], receipt['oem'], receipt['map_sha256'], self.source_remote, preimage, receipt['root29_sha256'], consent, remote_log]
        self.journal['factory']['helper_journal'] = remote_log
        self._checkpoint()
        try:
            result = self.backend._run(' '.join(shlex.quote(x) for x in args), timeout=600)
            expected = b'WEBUI25_SELECTED_FORMAT_VERIFIED' if mode == '--format-selected' else b'WEBUI25_FULL_ORIGINAL_VERIFIED'
            if result.returncode or expected not in result.stdout:
                raise n.ReleaseError('Factory operation did not complete; restore the verified original backup before rebooting')
        except BaseException:
            self.journal['phase'] = 'factory-recovery-required'
            n._save_journal(self.report_dir, self.journal)
            raise
        finally:
            try:
                log = self.backend.read_bytes(remote_log)
                private = self.report_dir / ('factory-' + nonce + '.private.log')
                private.write_bytes(log)
                n._private(private)
            except Exception:
                pass

    def format_and_write_root(self, root_node):
        if self.journal.get('factory'):
            raise n.ReleaseError('An existing factory attempt must be restored before starting a new format')
        receipt = self.check()
        self._prepare_source(receipt)
        self._unmount()
        preimage = self._raw_sha()
        if preimage != receipt['original25_sha256']:
            raise n.ReleaseError('Original WEBUI changed after backup; no initial erase is permitted')
        self.journal['factory'] = {'state': 'factory-format-started', 'original25_sha256': receipt['original25_sha256'], 'root29_sha256': receipt['root29_sha256'], 'transaction': receipt['transaction']}
        self.journal['phase'] = 'factory-format-started'
        self._checkpoint()  # durable caller intent BEFORE any raw erase request
        self._apply('--format-selected', receipt, preimage)
        result = self.backend._run('mount -t jffs2 -o rw ' + n.CONCAT_NODE + ' ' + n.CONCAT_MOUNT, timeout=120)
        if result.returncode:
            self.journal['phase'] = 'factory-recovery-required'; n._save_journal(self.report_dir, self.journal)
            raise n.ReleaseError('Blank concat could not be initialized as JFFS2; restore the original WEBUI backup')
        path = n.CONCAT_MOUNT + '/openwrt-root.squashfs'
        staged = path + '.new-' + self.job
        self.backend.write_file(staged, root_node['data'], root_node['mode'])
        n._verify_node(self.backend, staged, root_node)
        n._sync(self.backend)
        self.backend.rename(staged, path)
        n._sync(self.backend)
        n._verify_node(self.backend, path, root_node)
        profile = self.backend.preflight()
        if not profile.get('webui_bounded_verified') or not profile.get('prepared_layout') or profile.get('concat_root_sha256') != root_node['sha256']:
            self.journal['phase'] = 'factory-recovery-required'; n._save_journal(self.report_dir, self.journal)
            raise n.ReleaseError('New root did not pass the exact concat/readback identity check')
        self.journal['factory']['state'] = 'root-verified'
        self.journal['phase'] = 'staged'
        self._checkpoint()

    def restore_original(self):
        if not self.journal.get('factory'):
            raise n.ReleaseError('Raw WEBUI restore is restricted to this recorded factory transaction')
        self._prepare_tool()
        receipt = self._receipt('factory-format-started')
        if any(self.journal['factory'].get(k) != receipt[k] for k in ('original25_sha256', 'root29_sha256', 'transaction')):
            raise n.ReleaseError('Factory rollback receipt differs from the original transaction')
        if self.backend.stat(self.source_remote) is None and self.backend.free_bytes('/online') < WEBUI_SIZE + n.FREE_MARGIN:
            # Restore is an explicit rollback: new roots absent in the original
            # verified snapshot may be removed to make source staging possible.
            # No unrelated file or pre-existing root is deleted.
            index, _ = n._load_snapshot(self.report_dir, self.journal)
            for logical, record in index['roots'].items():
                if logical.startswith('/online/') and not record['present'] and self.backend.stat(n.device_path(logical)) is not None:
                    self.backend.remove_managed(n.device_path(logical))
                    n._sync(self.backend)
                    if self.backend.free_bytes('/online') >= WEBUI_SIZE + n.FREE_MARGIN:
                        break
        self._prepare_source(receipt)
        self._unmount()
        preimage = self._raw_sha()
        if preimage != receipt['original25_sha256']:
            self._apply('--restore-original', receipt, preimage)
        if self._raw_sha() != receipt['original25_sha256']:
            raise n.ReleaseError('Complete original WEBUI readback does not match its backup')
        self.journal['factory']['state'] = 'original-restored'
        self._checkpoint()

    def cleanup_source(self):
        if self.backend.stat(self.source_remote) is not None:
            self.backend.remove_staging(self.source_remote, self.job)
            n._sync(self.backend)


def write_readonly_check_plan(raw_dir, output):
    """Generate a real, hash-verified receipt and argv for the sole live actor."""
    output = Path(output)
    receipt = receipt_for_backup(raw_dir, 'own414-20261111-readonly-helper-check')
    output.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    with output.open('xb') as handle:
        n._private(output)
        handle.write(receipt['bytes'])
        handle.flush(); os.fsync(handle.fileno())
    remote = '/run/b535-webui-readonly-check.receipt'
    return {'receipt_file': str(output), 'remote_receipt': remote, 'helper_sha256': TOOL_SHA256,
            'argv': [TOOL_REMOTE, '--check', remote, receipt['sha256'], receipt['oem'], receipt['map_sha256']],
            'original25_sha256': receipt['original25_sha256'], 'root29_sha256': receipt['root29_sha256']}


if __name__ == '__main__':
    import argparse
    parser = argparse.ArgumentParser(description='Generate a read-only factory helper check from a complete verified backup')
    parser.add_argument('--raw-backup-dir', required=True)
    parser.add_argument('--receipt-output', required=True)
    args = parser.parse_args()
    try:
        print(json.dumps(write_readonly_check_plan(args.raw_backup_dir, args.receipt_output)))
    except Exception as exc:
        raise SystemExit('Cannot generate a verified receipt: ' + str(exc))
