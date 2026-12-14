"""FileTool (compat stub, GD backend).

Chỉ cần đủ để ``subagent.delegation`` import & nhận diện qua ``isinstance``.
GD backend KHÔNG dùng FileTool — nó không bao giờ nằm trong tool set của
Planner/Layout/FX agent, nên bản đầy đủ (đọc/ghi file qua Workspace) không cần
mang theo.
"""

from __future__ import annotations

from kinetic_sdk.tool.base import Tool, ToolResult


class FileTool(Tool):
    name = "file"
    description = "File editor (compat stub — không dùng trong GD backend)."
    parameters = {"type": "object", "properties": {}}

    def execute(self, **params):
        raise NotImplementedError("FileTool không được dùng trong GD backend.")

    def _clone_for(self) -> "FileTool":
        return FileTool()