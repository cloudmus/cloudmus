"""Exercise each backend through its packaged command and stdio pipes."""

import json
import pathlib
import subprocess
import sys


def main(install_dir: pathlib.Path) -> None:
    python = install_dir / "python" / "python.exe"
    for backend_id in ("local-folder", "yandex-music", "youtube-music"):
        manifest = json.loads((install_dir / "backends" / f"{backend_id}.json").read_text(encoding="utf-8"))
        argv = manifest["argv"]
        argv[0] = str((install_dir / "backends" / argv[0]).resolve())
        expected = install_dir / "backends" / "cloudmus-backend-local-folder.exe" if backend_id == "local-folder" else python
        assert pathlib.Path(argv[0]).resolve() == expected.resolve(), argv
        request = {
            "jsonrpc": "2.0",
            "id": 1,
            "method": "initialize",
            "params": {"protocolVersion": "1.8", "front": {"name": "windows-smoke", "version": "0.0.0"}},
        }
        proc = subprocess.Popen(
            argv, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            creationflags=subprocess.CREATE_NO_WINDOW,
        )
        errors = b""
        try:
            output, errors = proc.communicate(json.dumps(request).encode("utf-8") + b"\n", timeout=30)
            messages = [json.loads(line) for line in output.decode("utf-8").splitlines()]
            message = messages[0] if messages else {}
            assert message.get("id") == 1 and "result" in message, (backend_id, message)
            print(f"{backend_id}: initialize OK")
        except Exception:
            print(errors.decode("utf-8", "replace"), file=sys.stderr)
            raise
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.communicate(timeout=10)
    check_js_runtime(python)


def check_js_runtime(python: pathlib.Path) -> None:
    """The YouTube backend finds the packaged JavaScript engine, and it runs."""
    code = (
        "import subprocess; from cloudmus_backend_ytmusic import playback; "
        "qjs = playback._bundled_js_runtime(); assert qjs, 'no packaged qjs'; "
        "print(subprocess.run([qjs, '-e', 'console.log(6 * 7)'], capture_output=True, text=True, check=True).stdout)"
    )
    result = subprocess.run([str(python), "-c", code], capture_output=True, text=True, timeout=60)
    assert result.returncode == 0 and result.stdout.strip() == "42", result.stderr
    print("youtube-music: JavaScript engine OK")


if __name__ == "__main__":
    main(pathlib.Path(sys.argv[1]))
