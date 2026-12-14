"""ToolRegistry (compat, GD backend) — tổ chức & tra cứu Tool.

Đủ cho agent loop tra tool theo tên + để UI/mods liệt kê capability.
Không thực thi tool ở đây (execution nằm trong Agent core).
"""

from __future__ import annotations

from typing import Any

from kinetic_sdk.tool.base import Tool, ToolResult


class ToolRegistryError(Exception):
    pass


class ToolRegistry:
    def __init__(self) -> None:
        self._tools: dict[str, Tool] = {}

    def register(self, tool: Tool, *, replace: bool = False) -> None:
        name = tool.name
        if name in self._tools and not replace:
            raise ToolRegistryError(f"Tool đã tồn tại: {name}")
        self._tools[name] = tool

    def register_many(self, tools: list[Tool], *, replace: bool = False) -> None:
        for tool in tools:
            self.register(tool, replace=replace)

    def get(self, name: str) -> Tool:
        try:
            return self._tools[name]
        except KeyError:
            raise ToolRegistryError(f"Tool không tồn tại: {name}") from None

    def has(self, name: str) -> bool:
        return name in self._tools

    def names(self) -> list[str]:
        return sorted(self._tools)

    def all(self) -> list[Tool]:
        return list(self._tools.values())

    def schemas(self) -> list[dict[str, Any]]:
        return [t.to_schema() for t in self._tools.values()]

    def __len__(self) -> int:
        return len(self._tools)