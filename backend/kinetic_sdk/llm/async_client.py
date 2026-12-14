"""Sync <-> Async bridge cho LLM client (compat GD backend)."""

from __future__ import annotations

import asyncio
from typing import Any

from kinetic_sdk.llm.client import AsyncLLMClient, LLMClient, LLMResponse


class SyncToAsyncLLMClient(AsyncLLMClient):
    """Bọc một LLMClient sync thành async (chạy qua ``asyncio.to_thread``)."""

    def __init__(self, inner: LLMClient) -> None:
        self._inner = inner
        self.model = getattr(inner, "model", "unknown")

    async def chat(self, messages, tools=None, system=None, **kwargs) -> LLMResponse:
        return await asyncio.to_thread(
            self._inner.chat, messages, tools=tools, system=system, **kwargs
        )