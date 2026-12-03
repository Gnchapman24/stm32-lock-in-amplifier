"""OS-level exclusive lock on .board-lock so only one agent touches the board.

Unlike a plain marker file, OS file locking (msvcrt on Windows, fcntl on POSIX)
is atomic and automatically released by the kernel if a process crashes.
"""

from __future__ import annotations

from datetime import datetime, timezone
import os
from pathlib import Path
from typing import IO

from .config import find_repo_root

if os.name == "nt":
    import msvcrt
else:
    import fcntl


class BoardLockedError(RuntimeError):
    """Raised when another process currently holds the board lock."""


class BoardLock:
    """Context manager acquiring an exclusive non-blocking OS lock on .board-lock."""

    def __init__(self, lock_path: Path | None = None, owner: str = "lockin_host") -> None:
        self.lock_path = lock_path if lock_path is not None else find_repo_root() / ".board-lock"
        self.owner = owner
        self._file: IO[bytes] | None = None

    def acquire(self) -> None:
        if self._file is not None:
            return
        self.lock_path.parent.mkdir(parents=True, exist_ok=True)
        # Open r+b if exists, else w+b (avoid truncating an existing lock holder's metadata).
        mode = "r+b" if self.lock_path.exists() else "w+b"
        f = self.lock_path.open(mode)
        try:
            f.seek(0)
            if os.name == "nt":
                # Ensure at least 1 byte exists for msvcrt byte-range locking.
                if self.lock_path.stat().st_size == 0:
                    f.write(b"\n")
                    f.flush()
                    f.seek(0)
                msvcrt.locking(f.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                fcntl.flock(f.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError as exc:
            f.close()
            holder = self._read_holder_hint()
            msg = f"Board is locked ({self.lock_path})"
            if holder:
                msg += f": {holder}"
            raise BoardLockedError(msg) from exc

        # Keep byte 0 locked; write human-readable metadata starting at byte 1.
        stamp = datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
        meta = f"\nowner={self.owner} pid={os.getpid()} acquired={stamp}\n".encode("ascii")
        try:
            f.seek(0)
            f.write(meta)
            f.truncate(len(meta))
            f.flush()
        except OSError:
            pass
        self._file = f

    def release(self) -> None:
        if self._file is None:
            return
        f = self._file
        self._file = None
        try:
            if os.name == "nt":
                f.seek(0)
                msvcrt.locking(f.fileno(), msvcrt.LK_UNLCK, 1)
            else:
                fcntl.flock(f.fileno(), fcntl.LOCK_UN)
        finally:
            f.close()

    def _read_holder_hint(self) -> str:
        try:
            raw = self.lock_path.read_bytes()
            return raw.decode("ascii", errors="replace").strip()
        except OSError:
            return ""

    def __enter__(self) -> BoardLock:
        self.acquire()
        return self

    def __exit__(self, exc_type, exc, tb) -> None:
        self.release()
