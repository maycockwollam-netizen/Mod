"""AgentMode (compat): FLASH/MAX routing enum."""

from __future__ import annotations

import enum


class AgentMode(enum.Enum):
    FLASH = "flash"
    MAX = "max"

    def escalates_to(self) -> "AgentMode":
        return AgentMode.MAX