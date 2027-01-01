import hashlib
import io
import json
import tempfile
import unittest
import zipfile
from contextlib import contextmanager, redirect_stderr, redirect_stdout
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import call, patch
from urllib.error import HTTPError

from tools import flash


class DownloadReleaseAssetsTests(unittest.TestCase):
    def test_flash_commands_use_latest_release_when_local_files_are_omitted(self):
        with tempfile.TemporaryDirectory() as temp_name:
            firmware_dir = Path(temp_name)
            for name in flash.ESP32_RELEASE_ASSETS:
                (firmware_dir / name).write_bytes(b"test")
            (firmware_dir / "gd32_full_flash.bin").write_bytes(b"\x00" * 8193)

            @contextmanager
            def use_local_release(asset_names, tag):
                self.assertIn(
                    tuple(asset_names),
                    (flash.ESP32_RELEASE_ASSETS, flash.GD32_RELEASE_ASSETS),
                )
                self.assertIsNone(tag)
                yield firmware_dir

            with patch.object(
                flash, "downloaded_release", side_effect=use_local_release
            ) as download:
                esp_args = flash.build_parser().parse_args(
                    ["esp32", "--port", "COM5", "--dry-run"]
                )
                self.assertEqual(flash.flash_esp32(esp_args), 0)
                gd32_args = flash.build_parser().parse_args(["gd32", "--dry-run"])
                self.assertEqual(flash.flash_gd32(gd32_args), 0)

            self.assertEqual(
                download.call_args_list,
                [
                    call(flash.ESP32_RELEASE_ASSETS, None),
                    call(flash.GD32_RELEASE_ASSETS, None),
                ],
            )

    def test_downloads_requested_asset_from_selected_release(self):
        release = {
            "tag_name": "v1.2.3",
            "assets": [
                {
                    "name": "firmware.bin",
                    "digest": "sha256:{}".format(
                        hashlib.sha256(b"firmware-data").hexdigest()
                    ),
                    "browser_download_url": (
                        "https://github.com/Veisen/SpacePI_X4L_CFW/"
                        "releases/download/v1.2.3/firmware.bin"
                    ),
                }
            ],
        }
        responses = [
            io.BytesIO(json.dumps(release).encode("utf-8")),
            io.BytesIO(b"firmware-data"),
        ]
        requests = []

        def fake_urlopen(request, timeout):
            requests.append((request, timeout))
            return responses.pop(0)

        with tempfile.TemporaryDirectory() as temp_name:
            destination = Path(temp_name)
            with patch.object(flash, "github_token", return_value="secret"), patch.object(
                flash.urllib.request, "urlopen", side_effect=fake_urlopen
            ):
                flash.download_release_assets(destination, ("firmware.bin",), "v1.2.3")

            self.assertEqual(
                requests[0][0].full_url,
                "https://api.github.com/repos/Veisen/SpacePI_X4L_CFW/releases/tags/v1.2.3",
            )
            self.assertEqual(
                requests[0][0].unredirected_hdrs["Authorization"],
                "Bearer secret",
            )
            self.assertNotIn("Authorization", requests[0][0].headers)
            self.assertEqual(requests[0][1], 60)
            self.assertEqual(
                (destination / "firmware.bin").read_bytes(),
                b"firmware-data",
            )
            self.assertFalse((destination / "firmware.bin.part").exists())

    def test_digest_mismatch_discards_partial_asset(self):
        release = {
            "tag_name": "v1.2.3",
            "assets": [
                {
                    "name": "firmware.bin",
                    "digest": "sha256:" + ("0" * 64),
                    "browser_download_url": (
                        "https://github.com/Veisen/SpacePI_X4L_CFW/"
                        "releases/download/v1.2.3/firmware.bin"
                    ),
                }
            ],
        }
        responses = [
            io.BytesIO(json.dumps(release).encode("utf-8")),
            io.BytesIO(b"firmware-data"),
        ]
        requests = []

        def fake_urlopen(request, timeout):
            requests.append((request, timeout))
            return responses.pop(0)

        with tempfile.TemporaryDirectory() as temp_name:
            destination = Path(temp_name)
            with patch.object(flash, "github_token", return_value=None), patch.object(
                flash.urllib.request, "urlopen", side_effect=fake_urlopen
            ):
                with self.assertRaisesRegex(flash.ToolError, "SHA-256 mismatch"):
                    flash.download_release_assets(
                        destination, ("firmware.bin",), "v1.2.3"
                    )

            self.assertFalse((destination / "firmware.bin").exists())
            self.assertFalse((destination / "firmware.bin.part").exists())
            self.assertEqual(len(requests), 2)

    def test_missing_release_asset_fails_before_download(self):
        release = {"tag_name": "v1.2.3", "assets": []}
        response = io.BytesIO(json.dumps(release).encode("utf-8"))
        with tempfile.TemporaryDirectory() as temp_name:
            with patch.object(flash, "github_token", return_value=None), patch.object(
                flash.urllib.request, "urlopen", return_value=response
            ) as urlopen:
                with self.assertRaisesRegex(flash.ToolError, "missing required asset"):
                    flash.download_release_assets(
                        Path(temp_name), ("firmware.bin",), None
                    )
            urlopen.assert_called_once()
            self.assertEqual(
                urlopen.call_args.args[0].full_url,
                "https://api.github.com/repos/Veisen/SpacePI_X4L_CFW/releases/latest",
            )

    def test_404_explains_release_access_requirements(self):
        error = HTTPError("https://api.github.com", 404, "Not Found", None, None)
        with patch.object(flash.urllib.request, "urlopen", side_effect=error):
            with self.assertRaisesRegex(flash.ToolError, "GH_TOKEN/GITHUB_TOKEN"):
                flash.open_github_url(
                    "https://api.github.com/repos/example/repo/releases/latest",
                    None,
                    "application/vnd.github+json",
                )


class OpenOcdDiagnosticsTests(unittest.TestCase):
    def test_missing_openocd_config_does_not_retry_or_report_idcode_failure(self):
        result = SimpleNamespace(
            returncode=1,
            stdout="",
            stderr="Error: Can't find interface/stlink-hla.cfg",
        )
        with redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()):
            with patch.object(
                flash, "run_openocd", return_value=result
            ) as run_openocd:
                with self.assertRaisesRegex(
                    flash.ToolError, r"OPENOCD_SCRIPTS.*interface and target"
                ):
                    flash.gd32_info("openocd", None)

        run_openocd.assert_called_once()

    def test_missing_openocd_scripts_are_downloaded_and_cached_by_revision(self):
        archive_buffer = io.BytesIO()
        with zipfile.ZipFile(archive_buffer, "w") as archive:
            archive.writestr(
                "openocd-e5888bda3/tcl/interface/stlink-hla.cfg", "interface"
            )
            archive.writestr(
                "openocd-e5888bda3/tcl/target/stm32f1x.cfg", "target"
            )
        archive_data = archive_buffer.getvalue()
        version = SimpleNamespace(
            returncode=0,
            stdout=(
                "xPack Open On-Chip Debugger "
                "0.12.0+dev-02228-ge5888bda3-dirty"
            ),
            stderr="",
        )

        def fake_urlopen(url, timeout):
            self.assertEqual(
                url, "https://github.com/openocd-org/openocd/archive/e5888bda3.zip"
            )
            self.assertEqual(timeout, 60)
            return io.BytesIO(archive_data)

        with tempfile.TemporaryDirectory() as temp_name:
            root = Path(temp_name)
            executable = root / "bin" / "openocd.exe"
            cache = root / "cache"
            with patch.object(flash.shutil, "which", return_value=str(executable)):
                with patch.object(
                    flash, "openocd_scripts_cache_dir", return_value=cache
                ):
                    with patch.object(
                        flash.subprocess, "run", return_value=version
                    ):
                        with patch.object(
                            flash.urllib.request,
                            "urlopen",
                            side_effect=fake_urlopen,
                        ) as urlopen:
                            first = flash.find_openocd(None)
                            second = flash.find_openocd(None)

            self.assertEqual(first, second)
            self.assertEqual(first[0], str(executable))
            scripts = first[1]
            if scripts is None:
                self.fail("OpenOCD scripts were not resolved.")
            self.assertTrue(
                (scripts / "interface" / "stlink-hla.cfg").is_file()
            )
            self.assertTrue((scripts / "target" / "stm32f1x.cfg").is_file())
            urlopen.assert_called_once()


class FlashHelpersTests(unittest.TestCase):
    def test_resolve_esp32_port_auto_detects_single_and_rejects_ambiguous(self):
        self.assertEqual(flash.resolve_esp32_port("COM9"), "COM9")
        with patch.object(flash, "detect_serial_ports", return_value=["COM7"]):
            self.assertEqual(flash.resolve_esp32_port(None), "COM7")
        with patch.object(flash, "detect_serial_ports", return_value=[]):
            with self.assertRaisesRegex(flash.ToolError, "No serial ports"):
                flash.resolve_esp32_port(None)
        with patch.object(flash, "detect_serial_ports", return_value=["COM3", "COM5"]):
            with self.assertRaisesRegex(flash.ToolError, "Multiple serial ports"):
                flash.resolve_esp32_port(None)

    def test_validate_nv_image_checks_size_and_magic(self):
        good = flash.NV_STORE_MAGIC.to_bytes(4, "little") + b"\x00" * (flash.CFG_FLASH_SIZE - 4)
        flash.validate_nv_image(good)
        with self.assertRaisesRegex(flash.ToolError, "exactly"):
            flash.validate_nv_image(b"short")
        bad_magic = b"\xFF" * flash.CFG_FLASH_SIZE
        with self.assertRaisesRegex(flash.ToolError, "Invalid NV magic"):
            flash.validate_nv_image(bad_magic)


if __name__ == "__main__":
    unittest.main()
