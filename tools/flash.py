#!/usr/bin/env python3
"""Flash or back up Space Pi X4L firmware using OpenOCD and esptool."""

import argparse
import hashlib
import json
import os
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import urllib.error
import urllib.parse
import urllib.request
import zipfile
from contextlib import contextmanager
from datetime import datetime
from pathlib import Path, PurePosixPath
from typing import Generator, Optional, Sequence, Tuple


GITHUB_REPOSITORY = "Veisen/SpacePI_X4L_CFW"
ESP32_RELEASE_ASSETS = (
    "esp32c3_bootloader.bin",
    "esp32c3_partitions.bin",
    "esp32c3_boot_app0.bin",
    "spacepi_x4l_esp32_ota.bin",
)
GD32_RELEASE_ASSETS = ("gd32_full_flash.bin",)
CFG_FLASH_ADDR = 0x0801F800
CFG_FLASH_SIZE = 2048
NV_STORE_MAGIC = 0x58344C31  # "X4L1"


class ToolError(RuntimeError):
    pass


def github_token() -> Optional[str]:
    token = os.environ.get("GH_TOKEN") or os.environ.get("GITHUB_TOKEN")
    if token:
        return token.strip()

    gh = shutil.which("gh")
    if gh:
        try:
            result = subprocess.run(
                [gh, "auth", "token"],
                check=False,
                capture_output=True,
                text=True,
                timeout=10,
            )
        except (OSError, subprocess.SubprocessError):
            return None
        if result.returncode == 0 and result.stdout.strip():
            return result.stdout.strip()
    return None


def open_github_url(url: str, token: Optional[str], accept: str):
    request = urllib.request.Request(url)
    request.add_header("Accept", accept)
    request.add_header("User-Agent", "SpacePi-X4L-firmware-tool")
    if token:
        request.add_unredirected_header("Authorization", "Bearer {}".format(token))
    try:
        return urllib.request.urlopen(request, timeout=60)
    except urllib.error.HTTPError as error:
        if error.code == 404:
            raise ToolError(
                "GitHub returned 404. The repository may be private or have no "
                "published release; authenticate with `gh auth login` or set "
                "GH_TOKEN/GITHUB_TOKEN with repository read access."
            ) from error
        if error.code in (401, 403):
            raise ToolError(
                "GitHub denied access to the release. Authenticate with "
                "`gh auth login` or set GH_TOKEN/GITHUB_TOKEN with repository read access."
            ) from error
        raise ToolError("GitHub request failed with HTTP {}.".format(error.code)) from error
    except urllib.error.URLError as error:
        raise ToolError("Could not reach GitHub: {}".format(error.reason)) from error


def download_release_assets(
    destination: Path, asset_names: Sequence[str], tag: Optional[str]
) -> None:
    token = github_token()
    if tag:
        release_path = "/releases/tags/{}".format(urllib.parse.quote(tag, safe=""))
    else:
        release_path = "/releases/latest"
    api_url = "https://api.github.com/repos{}{}".format(
        "/" + GITHUB_REPOSITORY, release_path
    )
    try:
        with open_github_url(api_url, token, "application/vnd.github+json") as response:
            release = json.loads(response.read().decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError) as error:
        raise ToolError("GitHub returned invalid release metadata.") from error
    if not isinstance(release, dict):
        raise ToolError("GitHub returned an unexpected release response.")

    release_tag = release.get("tag_name")
    assets = release.get("assets")
    if not isinstance(release_tag, str) or not isinstance(assets, list):
        raise ToolError("GitHub release metadata is missing its tag or asset list.")

    asset_details = {}
    for asset in assets:
        if isinstance(asset, dict):
            name = asset.get("name")
            url = asset.get("browser_download_url")
            if isinstance(name, str) and isinstance(url, str):
                asset_details[name] = (url, asset.get("digest"))
    missing = [name for name in asset_names if name not in asset_details]
    if missing:
        raise ToolError(
            "Release {} is missing required asset(s): {}.".format(
                release_tag, ", ".join(missing)
            )
        )

    print("Downloading firmware from GitHub Release {}.".format(release_tag))
    for name in asset_names:
        asset_url, digest = asset_details[name]
        parsed_url = urllib.parse.urlparse(asset_url)
        if parsed_url.scheme != "https" or parsed_url.hostname != "github.com":
            raise ToolError("Release asset has an unexpected download URL: {}".format(name))
        expected_hash = None
        if digest is not None:
            if not isinstance(digest, str):
                raise ToolError("Release asset has an invalid SHA-256 digest: {}".format(name))
            match = re.fullmatch(r"sha256:([0-9a-fA-F]{64})", digest)
            if not match:
                raise ToolError("Release asset has an unsupported SHA-256 digest: {}".format(name))
            expected_hash = match.group(1).lower()
        target = destination / name
        partial = destination / (name + ".part")
        try:
            with open_github_url(
                asset_url, token, "application/octet-stream"
            ) as response, partial.open("wb") as output:
                shutil.copyfileobj(response, output)
            if partial.stat().st_size == 0:
                raise ToolError("Downloaded release asset is empty: {}".format(name))
            if expected_hash and file_hash(partial) != expected_hash:
                raise ToolError("SHA-256 mismatch for downloaded release asset: {}".format(name))
            partial.replace(target)
        finally:
            if partial.exists():
                partial.unlink()
        print("Downloaded {} ({} bytes).".format(name, target.stat().st_size))


@contextmanager
def downloaded_release(
    asset_names: Sequence[str], tag: Optional[str]
) -> Generator[Path, None, None]:
    with tempfile.TemporaryDirectory(prefix="spacepi-x4l-release-") as temp_name:
        directory = Path(temp_name)
        download_release_assets(directory, asset_names, tag)
        yield directory


def print_command(command: Sequence[str]) -> None:
    print("$ " + shlex.join(command))


def confirm(prompt: str, expected: str, skip: bool = False) -> None:
    if skip:
        return
    answer = input("{} Type {} to continue: ".format(prompt, expected))
    if answer != expected:
        raise ToolError("Cancelled; safety confirmation did not match.")


def detect_serial_ports() -> Sequence[str]:
    """Return sorted list of available serial ports (zero external deps required)."""
    ports = []
    try:
        from serial.tools import list_ports  # type: ignore

        ports = [p.device for p in list_ports.comports() if p.device]
    except Exception:
        ports = []

    if not ports and sys.platform == "win32":
        try:
            result = subprocess.run(
                ["reg", "query", r"HKLM\HARDWARE\DEVICEMAP\SERIALCOMM"],
                check=False,
                capture_output=True,
                text=True,
                timeout=5,
            )
            if result.returncode == 0:
                for line in result.stdout.splitlines():
                    match = re.search(r"(COM\d+)\s*$", line.strip(), re.IGNORECASE)
                    if match:
                        ports.append(match.group(1).upper())
        except (OSError, subprocess.SubprocessError):
            pass
    elif not ports:
        dev = Path("/dev")
        if dev.is_dir():
            for pattern in ("ttyACM*", "ttyUSB*", "cu.usbmodem*", "cu.usbserial*"):
                ports.extend(str(p) for p in dev.glob(pattern))

    seen = []
    for port in sorted(set(ports), key=lambda s: (re.sub(r"\d+$", "", s), int(re.search(r"(\d+)$", s).group(1)) if re.search(r"(\d+)$", s) else 0)):
        seen.append(port)
    return seen


def resolve_esp32_port(requested: Optional[str]) -> str:
    if requested:
        return requested
    ports = detect_serial_ports()
    if len(ports) == 1:
        print("Auto-detected serial port: {}".format(ports[0]))
        return ports[0]
    if not ports:
        raise ToolError(
            "No serial ports detected. Connect the ESP32-C3 over USB or pass --port."
        )
    raise ToolError(
        "Multiple serial ports detected ({}). Pass --port explicitly.".format(
            ", ".join(ports)
        )
    )


def validate_nv_image(data: bytes) -> None:
    if len(data) != CFG_FLASH_SIZE:
        raise ToolError(
            "NV image must be exactly {} bytes (got {}).".format(CFG_FLASH_SIZE, len(data))
        )
    magic = int.from_bytes(data[:4], "little")
    if magic != NV_STORE_MAGIC:
        raise ToolError(
            "Invalid NV magic 0x{:08x} (expected 0x{:08x} 'X4L1').".format(
                magic, NV_STORE_MAGIC
            )
        )


def platformio_core_dirs() -> Sequence[Path]:
    candidates = []
    for variable in ("PLATFORMIO_CORE_DIR", "PLATFORMIO_HOME"):
        value = os.environ.get(variable)
        if value:
            candidates.append(Path(value).expanduser())

    try:
        result = subprocess.run(
            [sys.executable, "-m", "platformio", "system", "info"],
            check=False,
            capture_output=True,
            text=True,
            timeout=15,
        )
    except (OSError, subprocess.SubprocessError):
        result = None
    if result and result.returncode == 0:
        match = re.search(
            r"(?mi)^PlatformIO Core Directory\s+(.+?)\s*$",
            result.stdout + result.stderr,
        )
        if match:
            candidates.append(Path(match.group(1).strip()))

    candidates.append(Path.home() / ".platformio")
    unique = []
    for candidate in candidates:
        resolved = candidate.expanduser()
        if resolved not in unique:
            unique.append(resolved)
    return unique


def openocd_scripts_cache_dir() -> Path:
    base = (
        os.environ.get("LOCALAPPDATA")
        or os.environ.get("XDG_CACHE_HOME")
        or str(Path.home() / ".cache")
    )
    return Path(base) / "SpacePI_X4L" / "openocd"


def has_openocd_scripts(scripts: Path) -> bool:
    return all(
        (scripts / config).is_file()
        for config in ("interface/stlink-hla.cfg", "target/stm32f1x.cfg")
    )


def download_openocd_scripts(executable: str) -> Path:
    try:
        version = subprocess.run(
            [executable, "--version"],
            check=False,
            capture_output=True,
            text=True,
            timeout=10,
        )
    except (OSError, subprocess.SubprocessError) as error:
        raise ToolError("Could not determine the OpenOCD source revision.") from error
    version_output = version.stdout + version.stderr
    revision_match = re.search(
        r"-g([0-9a-f]{7,40})(?:-dirty)?\b", version_output, re.IGNORECASE
    )
    if version.returncode != 0 or not revision_match:
        raise ToolError(
            "OpenOCD scripts are missing and this OpenOCD build does not report "
            "its source revision. Install OpenOCD with its scripts, or set "
            "OPENOCD_SCRIPTS to the complete scripts directory."
        )

    revision = revision_match.group(1).lower()
    cache_root = openocd_scripts_cache_dir()
    cached_scripts = cache_root / revision / "tcl"
    if has_openocd_scripts(cached_scripts):
        return cached_scripts

    print("Downloading matching OpenOCD scripts for revision {}.".format(revision))
    archive_url = (
        "https://github.com/openocd-org/openocd/archive/{}.zip".format(revision)
    )
    cache_root.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(
        prefix="spacepi-openocd-scripts-", dir=str(cache_root)
    ) as temp_name:
        temp_dir = Path(temp_name)
        archive_path = temp_dir / "openocd.zip"
        staging_scripts = temp_dir / "tcl"
        try:
            with urllib.request.urlopen(archive_url, timeout=60) as response:
                with archive_path.open("wb") as output:
                    shutil.copyfileobj(response, output)
        except (OSError, urllib.error.URLError) as error:
            raise ToolError(
                "Could not download OpenOCD scripts for revision {}. Check the "
                "internet connection and try again.".format(revision)
            ) from error

        try:
            with zipfile.ZipFile(str(archive_path)) as archive:
                for member in archive.infolist():
                    parts = PurePosixPath(member.filename).parts
                    if len(parts) < 3 or parts[1] != "tcl":
                        continue
                    relative_parts = parts[2:]
                    if any(
                        part in ("", ".", "..") or "\\" in part or ":" in part
                        for part in relative_parts
                    ):
                        raise ToolError("OpenOCD source archive has an unsafe path.")
                    target = staging_scripts.joinpath(*relative_parts)
                    if member.is_dir():
                        target.mkdir(parents=True, exist_ok=True)
                        continue
                    target.parent.mkdir(parents=True, exist_ok=True)
                    with archive.open(member) as source, target.open("wb") as output:
                        shutil.copyfileobj(source, output)
        except (OSError, zipfile.BadZipFile) as error:
            raise ToolError("Downloaded OpenOCD source archive is invalid.") from error

        if not has_openocd_scripts(staging_scripts):
            raise ToolError(
                "OpenOCD source revision {} does not include the required "
                "ST-Link HLA and STM32F1 scripts.".format(revision)
            )

        cached_scripts.parent.mkdir(parents=True, exist_ok=True)
        try:
            shutil.copytree(staging_scripts, cached_scripts, dirs_exist_ok=True)
        except OSError as error:
            raise ToolError("Could not cache the downloaded OpenOCD scripts.") from error

    print("Installed matching OpenOCD scripts in {}.".format(cached_scripts))
    return cached_scripts


def find_openocd(explicit_path: Optional[str]) -> Tuple[str, Optional[Path]]:
    configured = explicit_path or os.environ.get("OPENOCD")
    executable = None
    if configured:
        executable = shutil.which(configured)
        if executable is None and Path(configured).is_file():
            executable = str(Path(configured).resolve())
        if executable is None:
            raise ToolError("OpenOCD executable was not found: {}".format(configured))
    else:
        executable = shutil.which("openocd")

    scripts_value = os.environ.get("OPENOCD_SCRIPTS")
    scripts = Path(scripts_value).expanduser() if scripts_value else None
    if scripts:
        if not scripts.is_dir():
            raise ToolError("OpenOCD scripts directory does not exist: {}".format(scripts))
        if not has_openocd_scripts(scripts):
            raise ToolError(
                "OPENOCD_SCRIPTS must contain interface/stlink-hla.cfg and "
                "target/stm32f1x.cfg: {}".format(scripts)
            )

    if executable is None:
        for core_dir in platformio_core_dirs():
            package_dirs = core_dir / "packages"
            candidates = sorted(package_dirs.glob("tool-openocd*/bin/openocd*"))
            if candidates:
                executable = str(candidates[0])
                package_root = candidates[0].parent.parent
                candidate_scripts = package_root / "openocd" / "scripts"
                if not scripts and has_openocd_scripts(candidate_scripts):
                    scripts = candidate_scripts
                break

    if executable is None:
        raise ToolError(
            "OpenOCD was not found. Install it, add it to PATH, set OPENOCD, "
            "or pass --openocd."
        )

    if not scripts:
        executable_path = Path(executable)
        executable_dir = executable_path.parent
        script_candidates = (
            executable_dir.parent / "openocd" / "scripts",
            executable_dir / "scripts",
            executable_dir.parent / "share" / "openocd" / "scripts",
        )
        scripts = next(
            (path for path in script_candidates if has_openocd_scripts(path)),
            None,
        )

    if not scripts:
        scripts = download_openocd_scripts(executable)
    return executable, scripts


def tcl_path(path: Path) -> str:
    normalized = path.resolve().as_posix()
    if "{" in normalized or "}" in normalized:
        raise ToolError("OpenOCD file paths cannot contain braces: {}".format(path))
    return "{{{}}}".format(normalized)


def openocd_command(
    executable: str,
    scripts: Optional[Path],
    commands: Sequence[str],
    under_reset: bool = False,
) -> Sequence[str]:
    result = [executable]
    if scripts:
        result.extend(["-s", str(scripts)])
    result.extend(
        [
            "-f",
            "interface/stlink-hla.cfg",
            "-c",
            "transport select hla_swd",
            "-c",
            "set CPUTAPID 0",
            "-c",
            "set FLASH_SIZE 0x40000",
            "-f",
            "target/stm32f1x.cfg",
            "-c",
            "adapter speed 1000",
        ]
    )
    if under_reset:
        result.extend(
            ["-c", "reset_config srst_only srst_nogate connect_assert_srst"]
        )
    result.extend(["-c", "init"])
    for command in commands:
        result.extend(["-c", command])
    result.extend(["-c", "shutdown"])
    return result


def run_openocd(
    executable: str,
    scripts: Optional[Path],
    commands: Sequence[str],
    under_reset: bool = False,
) -> subprocess.CompletedProcess:
    command = openocd_command(executable, scripts, commands, under_reset)
    try:
        return subprocess.run(
            command,
            check=False,
            capture_output=True,
            text=True,
            timeout=180,
        )
    except subprocess.TimeoutExpired as error:
        raise ToolError("OpenOCD timed out while communicating with the target.") from error


def print_process_output(result: subprocess.CompletedProcess) -> None:
    if result.stdout:
        print(result.stdout, end="" if result.stdout.endswith("\n") else "\n")
    if result.stderr:
        print(result.stderr, end="" if result.stderr.endswith("\n") else "\n", file=sys.stderr)


def file_hash(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def flash_gd32_image(args: argparse.Namespace, firmware: Path) -> int:
    firmware = firmware.resolve()
    if not firmware.is_file() or firmware.name.lower() != "gd32_full_flash.bin":
        raise ToolError("Expected a file named gd32_full_flash.bin.")
    if not 8192 < firmware.stat().st_size <= 131072:
        raise ToolError("Unexpected GD32 image size: {} bytes.".format(firmware.stat().st_size))
    print("Firmware: {}".format(firmware))
    print("Size:     {} bytes".format(firmware.stat().st_size))
    print("SHA-256:  {}".format(file_hash(firmware)))

    executable = "openocd"
    scripts = None
    if not args.dry_run:
        executable, scripts = find_openocd(args.openocd)
        confirm(
            "Ensure the dryer is unplugged from mains before SWD programming.",
            "UNPLUGGED",
            skip=getattr(args, "yes", False),
        )

    command = openocd_command(
        executable,
        scripts,
        ["program {} 0x08000000 verify reset".format(tcl_path(firmware))],
    )
    print_command(command)
    if args.dry_run:
        return 0

    result = run_openocd(
        executable,
        scripts,
        ["program {} 0x08000000 verify reset".format(tcl_path(firmware))],
    )
    print_process_output(result)
    if result.returncode != 0 or "Verified OK" not in result.stdout + result.stderr:
        raise ToolError("OpenOCD programming or verification failed.")
    print("GD32 programming and verification completed successfully.")
    return 0


def flash_gd32(args: argparse.Namespace) -> int:
    if args.firmware:
        if args.tag:
            raise ToolError("--tag can only be used when downloading a release.")
        return flash_gd32_image(args, args.firmware)
    with downloaded_release(GD32_RELEASE_ASSETS, args.tag) as firmware_dir:
        return flash_gd32_image(args, firmware_dir / "gd32_full_flash.bin")


def openocd_word(output: str, address: int) -> Optional[int]:
    match = re.search(
        r"(?im)0x{:08x}:\s+([0-9a-f]{{8}})".format(address),
        output,
    )
    if not match:
        return None
    return int(match.group(1), 16)


def missing_openocd_config(output: str) -> Optional[str]:
    for config in ("interface/stlink-hla.cfg", "target/stm32f1x.cfg"):
        if "can't find {}".format(config) in output.lower():
            return config
    return None


def raise_for_missing_openocd_config(result: subprocess.CompletedProcess) -> None:
    missing_config = missing_openocd_config(result.stdout + result.stderr)
    if missing_config:
        print_process_output(result)
        raise ToolError(
            "OpenOCD could not find {}. Set OPENOCD_SCRIPTS to the OpenOCD "
            "scripts directory containing the interface and target folders."
            .format(missing_config)
        )


def gd32_info(
    executable: str, scripts: Optional[Path]
) -> Tuple[int, int, int, bool]:
    commands = [
        "mdw 0xE0042000",
        "mdw 0x1FFFF7E0",
        "mdw 0x4002201C",
    ]
    result = run_openocd(executable, scripts, commands)
    raise_for_missing_openocd_config(result)
    output = result.stdout + result.stderr
    under_reset = False
    id_code = openocd_word(output, 0xE0042000)
    if id_code is None:
        print("SWD connection without reset failed; retrying under reset.")
        result = run_openocd(executable, scripts, commands, under_reset=True)
        under_reset = True
        raise_for_missing_openocd_config(result)
        output = result.stdout + result.stderr
        id_code = openocd_word(output, 0xE0042000)
    if result.returncode != 0 or id_code is None:
        print_process_output(result)
        raise ToolError("Could not read the GD32 IDCODE. Check SWD wiring and power.")

    size_word = openocd_word(output, 0x1FFFF7E0)
    option_status = openocd_word(output, 0x4002201C)
    if size_word is None or option_status is None:
        print_process_output(result)
        raise ToolError("Could not read flash size or protection status.")
    flash_kb = size_word & 0xFFFF
    if not 0 < flash_kb <= 512:
        raise ToolError("Unexpected flash size reported by target: {} KB.".format(flash_kb))
    return id_code, flash_kb, option_status, under_reset


def backup_gd32(args: argparse.Namespace) -> int:
    output_dir = args.output_dir.resolve()
    executable = "openocd"
    scripts = None
    if not args.dry_run:
        executable, scripts = find_openocd(args.openocd)
        confirm(
            "Disconnect the dryer from mains before connecting the ST-Link.",
            "UNPLUGGED",
            skip=getattr(args, "yes", False),
        )

    if args.dry_run:
        print("Would read the GD32 flash twice and save matching data under {}.".format(output_dir))
        return 0

    output_dir.mkdir(parents=True, exist_ok=True)
    id_code, flash_kb, option_status, under_reset = gd32_info(executable, scripts)
    if option_status & 0x2:
        raise ToolError("Read protection is active; no protection settings were changed.")

    flash_size = flash_kb * 1024
    with tempfile.TemporaryDirectory(prefix=".gd32-read-", dir=str(output_dir)) as temp_name:
        temp_dir = Path(temp_name)
        read_paths = [temp_dir / "read1.bin", temp_dir / "read2.bin"]
        for index, read_path in enumerate(read_paths, start=1):
            command = "dump_image {} 0x08000000 {}".format(
                tcl_path(read_path), flash_size
            )
            result = run_openocd(
                executable,
                scripts,
                [command],
                under_reset=under_reset,
            )
            if result.returncode != 0 or not read_path.is_file():
                print_process_output(result)
                raise ToolError("GD32 flash read {} failed.".format(index))
            if read_path.stat().st_size != flash_size:
                raise ToolError("GD32 flash read {} was incomplete.".format(index))
            print("Read {}: {} bytes, SHA-256 {}".format(index, flash_size, file_hash(read_path)))

        hash1, hash2 = file_hash(read_paths[0]), file_hash(read_paths[1])
        if hash1 != hash2:
            raise ToolError("The two reads differ; no backup was saved.")

        timestamp = datetime.now().strftime("%Y%m%d-%H%M%S-%f")
        backup_path = output_dir / "gd32f303cb-flash-{}KB-{}.bin".format(
            flash_kb, timestamp
        )
        shutil.move(str(read_paths[0]), str(backup_path))
        backup_path.with_suffix(backup_path.suffix + ".sha256").write_text(
            "{}  {}\n".format(hash1, backup_path.name),
            encoding="ascii",
        )

    print("GD32 IDCODE: 0x{:08x}".format(id_code))
    print("Saved verified backup: {}".format(backup_path))
    print("SHA-256: {}".format(hash1))
    return 0


def list_ports_cmd(args: argparse.Namespace) -> int:
    ports = detect_serial_ports()
    if args.json:
        print(json.dumps(list(ports)))
    elif ports:
        for port in ports:
            print(port)
    else:
        print("No serial ports detected.")
    return 0


def doctor_cmd(args: argparse.Namespace) -> int:
    print("Python: {}".format(sys.version.split()[0]))
    try:
        import importlib.util
        has_pio = importlib.util.find_spec("platformio") is not None
    except Exception:
        has_pio = False
    esptool_bin = shutil.which("esptool.py") or shutil.which("esptool")
    print("PlatformIO: {}".format("OK" if has_pio else "not installed"))
    print("esptool: {}".format(esptool_bin if esptool_bin else ("via PlatformIO" if has_pio else "not found")))
    ports = detect_serial_ports()
    print("Serial ports: {}".format(", ".join(ports) if ports else "none detected"))
    try:
        executable, scripts = find_openocd(args.openocd)
        print("OpenOCD: {} (scripts: {})".format(executable, scripts or "default"))
        if args.probe_stlink:
            id_code, flash_kb, option_status, under_reset = gd32_info(executable, scripts)
            print(
                "ST-Link / GD32: IDCODE=0x{:08x}, flash={} KB, RDP={}, under_reset={}".format(
                    id_code, flash_kb, "ON" if (option_status & 0x2) else "OFF", under_reset
                )
            )
    except ToolError as error:
        print("OpenOCD: MISSING ({})".format(error))
        return 1
    return 0


def backup_nv(args: argparse.Namespace) -> int:
    output_dir = args.output_dir.resolve()
    if args.dry_run:
        print(
            "Would read {} bytes from 0x{:08x} and save under {}.".format(
                CFG_FLASH_SIZE, CFG_FLASH_ADDR, output_dir
            )
        )
        return 0
    executable, scripts = find_openocd(args.openocd)
    confirm(
        "Disconnect the dryer from mains before reading GD32 NV settings.",
        "UNPLUGGED",
        skip=getattr(args, "yes", False),
    )
    output_dir.mkdir(parents=True, exist_ok=True)
    _, _, option_status, under_reset = gd32_info(executable, scripts)
    if option_status & 0x2:
        raise ToolError("Read protection is active; cannot read NV page.")
    timestamp = datetime.now().strftime("%Y%m%d-%H%M%S")
    out_path = output_dir / "gd32-nv-{}.bin".format(timestamp)
    command = "dump_image {} 0x{:08x} {}".format(
        tcl_path(out_path), CFG_FLASH_ADDR, CFG_FLASH_SIZE
    )
    result = run_openocd(executable, scripts, [command], under_reset=under_reset)
    if result.returncode != 0 or not out_path.is_file():
        print_process_output(result)
        raise ToolError("GD32 NV backup failed.")
    data = out_path.read_bytes()
    magic = int.from_bytes(data[:4], "little") if len(data) >= 4 else 0
    print("Saved NV backup: {} ({} bytes)".format(out_path, len(data)))
    print("SHA-256: {}".format(file_hash(out_path)))
    if magic != NV_STORE_MAGIC:
        print("Note: NV page appears empty/uninitialized (magic=0x{:08x}).".format(magic))
    return 0


def restore_nv(args: argparse.Namespace) -> int:
    image = args.file.resolve()
    if not image.is_file():
        raise ToolError("NV image does not exist: {}".format(image))
    validate_nv_image(image.read_bytes())
    print("NV image: {} ({} bytes)".format(image, CFG_FLASH_SIZE))
    print("SHA-256:  {}".format(file_hash(image)))
    if args.dry_run:
        print("Would write {} to 0x{:08x}.".format(image, CFG_FLASH_ADDR))
        return 0
    executable, scripts = find_openocd(args.openocd)
    confirm(
        "Disconnect the dryer from mains before writing GD32 NV settings.",
        "UNPLUGGED",
        skip=getattr(args, "yes", False),
    )
    cmd = "program {} 0x{:08x} verify reset".format(tcl_path(image), CFG_FLASH_ADDR)
    result = run_openocd(executable, scripts, [cmd])
    print_process_output(result)
    if result.returncode != 0 or "Verified OK" not in result.stdout + result.stderr:
        raise ToolError("GD32 NV restore failed.")
    print("GD32 NV settings restored and verified successfully.")
    return 0


def esptool_command(args: argparse.Namespace, images: Sequence[Tuple[str, Path]]) -> Sequence[str]:
    command = [
        sys.executable,
        "-m",
        "platformio",
        "pkg",
        "exec",
        "-p",
        "tool-esptoolpy",
        "--",
        "esptool.py",
        "--chip",
        "esp32c3",
        "--port",
        args.port,
        "--baud",
        str(args.baud),
        "--before",
        "default_reset",
        "--after",
        "hard_reset",
        "write_flash",
        "-z",
        "--verify",
        "--flash_mode",
        "dio",
        "--flash_freq",
        "80m",
        "--flash_size",
        "detect",
    ]
    for address, path in images:
        command.extend([address, str(path)])
    return command


def flash_esp32_from_directory(
    args: argparse.Namespace, firmware_dir: Path
) -> int:
    firmware_dir = firmware_dir.resolve()
    if not firmware_dir.is_dir():
        raise ToolError("Firmware directory does not exist: {}".format(firmware_dir))

    specs = (
        ("esp32c3_bootloader.bin", "0x0000", 0x8000),
        ("esp32c3_partitions.bin", "0x8000", 0x1000),
        ("esp32c3_boot_app0.bin", "0xe000", 0x2000),
        ("spacepi_x4l_esp32_ota.bin", "0x10000", 0x1E0000),
    )
    images = []
    for name, address, maximum_size in specs:
        path = firmware_dir / name
        if not path.is_file():
            raise ToolError("Required ESP32 image is missing: {}".format(path))
        size = path.stat().st_size
        if not 0 < size <= maximum_size:
            raise ToolError("Unexpected size for {}: {} bytes.".format(name, size))
        print(
            "{}  {}  {} bytes  SHA-256 {}".format(
                address, name, size, file_hash(path)
            )
        )
        images.append((address, path))

    args.port = resolve_esp32_port(getattr(args, "port", None))
    command = esptool_command(args, images)
    print_command(command)
    if args.dry_run:
        return 0
    confirm(
        "Ensure USB is the only power source for the ESP32; do not connect dryer 5 V.",
        "USB-ONLY",
        skip=getattr(args, "yes", False),
    )
    try:
        if getattr(sys, "frozen", False):
            import esptool  # type: ignore

            esp_args = command[command.index("esptool.py") + 1 :]
            esptool.main(esp_args)
            print("ESP32-C3 programming and verification completed successfully.")
            return 0
        result = subprocess.run(command, check=False, timeout=600)
    except SystemExit as error:
        if error.code not in (0, None):
            raise ToolError("esptool failed with exit code {}.".format(error.code)) from error
        print("ESP32-C3 programming and verification completed successfully.")
        return 0
    except FileNotFoundError as error:
        raise ToolError(
            "Python or PlatformIO was not found. Install PlatformIO and tool-esptoolpy."
        ) from error
    except subprocess.TimeoutExpired as error:
        raise ToolError("ESP32 flashing timed out.") from error
    if result.returncode != 0:
        raise ToolError("esptool/PlatformIO failed with exit code {}.".format(result.returncode))
    print("ESP32-C3 programming and verification completed successfully.")
    return 0


def flash_esp32(args: argparse.Namespace) -> int:
    if args.directory:
        if args.tag:
            raise ToolError("--tag can only be used when downloading a release.")
        return flash_esp32_from_directory(args, args.directory)
    with downloaded_release(ESP32_RELEASE_ASSETS, args.tag) as firmware_dir:
        return flash_esp32_from_directory(args, firmware_dir)


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__)
    subparsers = parser.add_subparsers(dest="operation", required=True)

    esp = subparsers.add_parser("esp32", help="flash ESP32-C3 from a local directory or GitHub Release")
    esp.add_argument("--directory", type=Path, help="use local firmware instead of downloading a release")
    esp.add_argument("--tag", help="release tag to download (default: latest published release)")
    esp.add_argument("--port", help="serial port, e.g. COM5 or /dev/ttyUSB0 (auto-detected if omitted)")
    esp.add_argument("--baud", type=int, default=460800)
    esp.add_argument("--yes", action="store_true", help="skip interactive safety confirmation prompt")
    esp.add_argument("--dry-run", action="store_true")
    esp.set_defaults(handler=flash_esp32)

    gd32 = subparsers.add_parser("gd32", help="flash GD32 from a local image or GitHub Release")
    gd32.add_argument("--firmware", type=Path, help="use a local image instead of downloading a release")
    gd32.add_argument("--tag", help="release tag to download (default: latest published release)")
    gd32.add_argument("--openocd")
    gd32.add_argument("--yes", action="store_true", help="skip interactive safety confirmation prompt")
    gd32.add_argument("--dry-run", action="store_true")
    gd32.set_defaults(handler=flash_gd32)

    backup = subparsers.add_parser("backup", help="read and verify a GD32 flash backup")
    backup.add_argument("--output-dir", type=Path, default=Path("backup"))
    backup.add_argument("--openocd")
    backup.add_argument("--yes", action="store_true", help="skip interactive safety confirmation prompt")
    backup.add_argument("--dry-run", action="store_true")
    backup.set_defaults(handler=backup_gd32)

    ports = subparsers.add_parser("ports", help="list detected serial ports")
    ports.add_argument("--json", action="store_true")
    ports.set_defaults(handler=list_ports_cmd)

    doc = subparsers.add_parser("doctor", help="check flashing tools, serial ports, and optionally ST-Link")
    doc.add_argument("--openocd")
    doc.add_argument("--probe-stlink", action="store_true", help="also try reading GD32 IDCODE over SWD")
    doc.set_defaults(handler=doctor_cmd)

    bnv = subparsers.add_parser("backup-nv", help="back up the 2 KB GD32 NV settings page (0x0801F800)")
    bnv.add_argument("--output-dir", type=Path, default=Path("backup"))
    bnv.add_argument("--openocd")
    bnv.add_argument("--yes", action="store_true")
    bnv.add_argument("--dry-run", action="store_true")
    bnv.set_defaults(handler=backup_nv)

    rnv = subparsers.add_parser("restore-nv", help="restore a verified 2 KB GD32 NV settings page (0x0801F800)")
    rnv.add_argument("--file", type=Path, required=True, help="path to gd32-nv-*.bin backup")
    rnv.add_argument("--openocd")
    rnv.add_argument("--yes", action="store_true")
    rnv.add_argument("--dry-run", action="store_true")
    rnv.set_defaults(handler=restore_nv)
    return parser


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    try:
        return args.handler(args)
    except (OSError, ToolError, ValueError) as error:
        print("Error: {}".format(error), file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
