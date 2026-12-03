"""Unit tests for OS-level .board-lock enforcement."""

from __future__ import annotations

from pathlib import Path
import pytest

from lockin_host.lock import BoardLock, BoardLockedError


def test_lock_acquire_and_release(tmp_path: Path) -> None:
    lock_file = tmp_path / ".board-lock"
    with BoardLock(lock_path=lock_file, owner="test-agent"):
        assert lock_file.exists()
        # A second lock on the same file must fail immediately.
        with pytest.raises(BoardLockedError):
            with BoardLock(lock_path=lock_file, owner="other-agent"):
                pass

    # After exiting, acquiring again must succeed.
    with BoardLock(lock_path=lock_file, owner="second-agent"):
        assert lock_file.exists()
