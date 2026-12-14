"""Workspace package (compat GD backend): chỉ mang phần cần thiết.

Không kéo DockerWorkspace/KubernetesWorkspace/RemoteAPIWorkspace (module nặng —
theo ràng buộc). Chỉ giữ ``Workspace``/``LocalWorkspace`` + file_lock.
"""

from kinetic_sdk.workspace.base import CommandResult, WorkspaceBase, WorkspaceError
from kinetic_sdk.workspace.filelock import (
    DEFAULT_LOCK_LEASE_SECONDS,
    FileLock,
    FileLockError,
    FileLockInfo,
    FileLockOwnershipError,
    FileLockRegistry,
    FileLockTimeoutError,
)
from kinetic_sdk.workspace.manager import (
    LocalWorkspace,
    PathTraversalError,
    Workspace,
)

__all__ = [
    "CommandResult", "WorkspaceBase", "WorkspaceError",
    "PathTraversalError", "Workspace", "LocalWorkspace",
    "FileLock", "FileLockInfo", "FileLockRegistry",
    "FileLockError", "FileLockOwnershipError", "FileLockTimeoutError",
    "DEFAULT_LOCK_LEASE_SECONDS",
]