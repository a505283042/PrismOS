#!/usr/bin/env python3
"""Verify the exact Prism multi-repository workspace and the shared ABI contract."""
import argparse
import hashlib
import importlib.util
import json
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LOCK_PATH = ROOT / "config/prism-workspace.lock.json"


def canonical_bytes(path):
    # The contract exporter canonicalizes text to LF; Git for Windows may checkout CRLF.
    return Path(path).read_bytes().replace(b'\r\n', b'\n')


def sha256(path):
    return hashlib.sha256(canonical_bytes(path)).hexdigest()


def git(root, *args):
    return subprocess.check_output(
        ["git", "-C", str(root), *args], text=True, stderr=subprocess.STDOUT
    ).strip()


def canonical_repository(url):
    value = url.strip()
    if value.startswith("git@github.com:"):
        value = "https://github.com/" + value.split(":", 1)[1]
    elif value.startswith("ssh://git@github.com/"):
        value = "https://github.com/" + value.split("github.com/", 1)[1]
    value = value.removesuffix(".git").rstrip("/")
    return value.removeprefix("https://github.com/")


def load_lock(path=LOCK_PATH):
    lock = json.loads(Path(path).read_text(encoding="utf-8"))
    if lock.get("schema") != 1 or lock.get("milestone") != "P1.3.3.0e":
        raise ValueError("Unsupported Prism workspace lock schema or milestone")
    firmware = lock.get('firmware_source', {})
    if (firmware.get('repository') != 'a505283042/PrismOS'
            or not re.fullmatch(r'[0-9a-f]{40}', firmware.get('revision', ''))
            or firmware.get('policy') != 'source-exact-metadata-only-descendants'):
        raise ValueError('Invalid locked PrismOS source revision')
    repositories = lock.get("repositories")
    if not isinstance(repositories, list) or not repositories:
        raise ValueError("Workspace lock has no repositories")
    ids = [item.get("id") for item in repositories]
    expected = {'prism-sdk', 'prism-apps', 'prism-sim', 'prism-themes', 'prism-fonts', 'prism-releases'}
    if len(ids) != len(set(ids)) or set(ids) != expected:
        raise ValueError('Workspace lock must contain exactly the six Prism peer repositories')
    for item in repositories:
        revision = item.get("revision", "")
        if not re.fullmatch(r"[0-9a-f]{40}", revision):
            raise ValueError("Invalid pinned commit for " + str(item.get("id")))
        if not item.get("repository") or not item.get("path"):
            raise ValueError("Repository identity/path missing for " + str(item.get("id")))
        if item['path'] != '../' + item['id'] or item['repository'] != 'a505283042/' + item['id']:
            raise ValueError('Unexpected workspace path/repository: ' + item['id'])
    return lock


METADATA_CHANGES = {
    'config/prism-workspace.lock.json', 'contract/release-matrix.json',
    'tools/check_workspace.py', 'tests/test_workspace_dependencies.py',
    # Offline package acceptance tools do not alter firmware runtime source.
    'tools/compatibility_regression.py', 'tests/test_compatibility_regression.py',
    '.github/workflows/workspace-contract.yml', '.github/workflows/publish-release.yml',
    'docs/DEVELOPMENT_PLAN.zh-CN.md', 'README.md',
    # Host test fixture updates do not alter the compiled firmware source.
    'tests/test_app_description.py', 'tests/test_fakepod_display.py',
    'tests/test_fakepod_lcd.py',
}


def verify_checkout(root, repository, require_clean=False):
    if not root.is_dir():
        raise ValueError(f'{repository} checkout not found: {root}')
    if Path(git(root, 'rev-parse', '--show-toplevel')).resolve() != root.resolve():
        raise ValueError(f'{root} is not the Git repository root')
    remote = canonical_repository(git(root, 'remote', 'get-url', 'origin'))
    if remote.lower() != repository.lower():
        raise ValueError(f'{repository} origin mismatch')
    if git(root, 'status', '--porcelain', '--untracked-files=no'):
        raise ValueError(f'{repository} has tracked working-tree changes')
    dirty = bool(git(root, 'status', '--porcelain'))
    if require_clean and dirty:
        raise ValueError(f'{repository} checkout is dirty')
    return git(root, 'rev-parse', 'HEAD'), dirty


def verify_firmware(lock, require_clean=False):
    source = lock['firmware_source']
    head, dirty = verify_checkout(ROOT, source['repository'], require_clean)
    revision = source['revision']
    if head != revision:
        # A lock cannot refer to its own Git commit. Allow only reviewed
        # integration metadata differences, never a different firmware source.
        git(ROOT, 'merge-base', '--is-ancestor', revision, head)
        changed = set(filter(None, git(ROOT, 'diff', '--no-renames', '--name-only',
                                       '-z', revision, head).split('\0')))
        unexpected = changed - METADATA_CHANGES
        if unexpected:
            raise ValueError('PrismOS source differs from lock: ' + ', '.join(sorted(unexpected)))
    return {'path': str(ROOT), 'revision': head, 'source_revision': revision, 'dirty': dirty}


def verify_repositories(lock, require_clean=False):
    result = {'PrismOS': verify_firmware(lock, require_clean)}
    for item in lock['repositories']:
        root = (ROOT / item['path']).resolve()
        actual, dirty = verify_checkout(root, item['repository'], require_clean)
        if actual != item['revision']:
            raise ValueError(f"{item['id']} revision mismatch: expected {item['revision']}, got {actual}")
        result[item['id']] = {'path': str(root), 'revision': actual, 'dirty': dirty}
    return result


def peer_root(lock, repo_id):
    return (ROOT / next(x['path'] for x in lock['repositories'] if x['id'] == repo_id)).resolve()


def verify_contract(lock):
    sdk = peer_root(lock, 'prism-sdk')
    contract = lock['contract']
    sdk_lock_path = sdk / contract['sdk_lock']
    sdk_lock = json.loads(sdk_lock_path.read_text(encoding='utf-8'))
    if sdk_lock.get('product') != contract['product'] or sdk_lock.get('abi') != contract['abi']:
        raise ValueError('Prism SDK contract identity/ABI differs from workspace lock')
    if sha256(sdk_lock_path) != contract['sdk_lock_sha256']:
        raise ValueError('Prism SDK contract/lock.json digest differs from workspace lock')
    for name, expected in sdk_lock['sha256'].items():
        path = (sdk / name).resolve()
        if not path.is_relative_to(sdk) or not path.is_file() or sha256(path) != expected:
            raise ValueError('Prism SDK contract lock mismatch: ' + name)

    # Apply the existing SDK importer transformation in memory. It converts
    # the firmware board descriptors into SDK hardware/ and CPU target files.
    # No import writes, compiler invocation, or device commands occur here.
    from export_contract import bundle_files, abi_version
    if abi_version() != contract['abi']:
        raise ValueError('Firmware ABI version differs from workspace lock')
    spec = importlib.util.spec_from_file_location('prism_sdk_contract_import', sdk / 'tools/import_contract.py')
    importer = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(importer)
    expected_files = importer.platform_files(bundle_files(), sdk)
    if set(expected_files) != set(sdk_lock['sha256']) | {'contract/lock.json'}:
        raise ValueError('Firmware export and SDK contract inventories differ')
    for name, expected in expected_files.items():
        if canonical_bytes(sdk / name) != expected:
            raise ValueError('Firmware-exported contract differs from SDK: ' + name)

    if sha256(ROOT / contract['firmware_header']) != contract['system_header_sha256']:
        raise ValueError('system.h digest differs from workspace lock')
    if sha256(sdk / contract['api_file']) != contract['api_sha256']:
        raise ValueError('Runtime API digest differs from workspace lock')

    sim = peer_root(lock, 'prism-sim')
    snapshot = json.loads((sim / 'src/sdk-compat.json').read_text(encoding='utf-8'))
    sdk_pin = next(x['revision'] for x in lock['repositories'] if x['id'] == 'prism-sdk')
    public_hashes = {k: v for k, v in sdk_lock['sha256'].items()
                     if k.startswith(('contract/', 'include/'))}
    api = json.loads((sdk / contract['api_file']).read_text(encoding='utf-8'))
    if (snapshot['sdkCommit'] != sdk_pin or snapshot['abi'] != contract['abi']
            or snapshot['contractHashes'] != public_hashes
            or sorted(snapshot['imports']) != sorted(api['imports']['env'])):
        raise ValueError('Simulator SDK revision or public contract snapshot differs')

    # Preserve the independent APP font resources and S31 architecture.
    import tomllib
    app = tomllib.loads((peer_root(lock, 'prism-apps') / 'HiFiPlayer/app.toml').read_text(encoding='utf-8'))
    metadata = app['app']
    if (metadata['id'] != 'aster.hifi' or metadata['abi'] != contract['abi']
            or app['sdk']['target'] != 'riscv'
            or 'fakepod-s31' not in metadata['supported_boards']
            or 'sd' not in metadata['permissions']):
        raise ValueError('HiFiPlayer target/ABI/storage differs from S31 baseline')
    if any(Path(x).name in ('paper-serif.bin', 'paper-bold.bin') for x in metadata.get('assets', [])):
        raise ValueError('HiFiPlayer must keep its dedicated lyrics fonts outside the APP package')


def verify_release_matrix(lock):
    matrix = json.loads((ROOT / "contract/release-matrix.json").read_text(encoding="utf-8"))
    by_id = {item["id"]: item for item in lock["repositories"]}
    catalog = peer_root(lock, 'prism-sdk') / 'toolchains/catalog.json'
    if sha256(catalog) != matrix['toolchain_catalog_sha256']:
        raise ValueError('SDK toolchain catalog differs from release matrix')
    profiles = json.loads(catalog.read_text(encoding='utf-8'))['boards']
    if (profiles['xtensa']['profile'] != matrix['toolchain_profile']
            or profiles['riscv']['profile'] != matrix['s31_toolchain_profile']):
        raise ValueError('Toolchain profile differs from release matrix')
    for key, repo_id in (("sdk", "prism-sdk"), ("apps", "prism-apps"), ("simulator", "prism-sim")):
        item = by_id[repo_id]
        if matrix[key].get("repository") != item["repository"]:
            raise ValueError("Release matrix repository differs for " + key)
        if matrix[key].get("revision") != item["revision"]:
            raise ValueError("Release matrix revision differs for " + key)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--require-clean", action="store_true")
    args = parser.parse_args()
    sys.dont_write_bytecode = True
    try:
        lock = load_lock()
        repositories = verify_repositories(lock, args.require_clean)
        verify_contract(lock)
        verify_release_matrix(lock)
    except (OSError, KeyError, ValueError, subprocess.CalledProcessError) as error:
        print(f"Prism workspace check failed: {error}", file=sys.stderr)
        return 1
    print("Prism workspace: PASS")
    for name, item in repositories.items():
        state = "dirty" if item["dirty"] else "clean"
        print(f"  {name}: {item['revision']} ({state})")
    print(f"  ABI: {lock['contract']['abi']} (headers and runtime API match)")
    print('  simulator contract and HiFiPlayer manifest: PASS')
    print("  release matrix: PASS")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
