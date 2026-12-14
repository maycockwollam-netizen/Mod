"""AsyncAgent (compat, GD backend) — gọn nhẹ, bọc sync Agent.

Chỉ cần đủ để các module ``subagent.async_*`` import & chạy; GD backend chủ
yếu dùng đường sync (``run_subagent``). Nếu LLM là ``AsyncLLMClient`` thì chạy
loop bất đồng bộ; nếu sync thì bridge qua thread.
"""

from __future__ import annotations

import asyncio
import json
from typing import Any

from kinetic_sdk.agent.agent import Agent, DEFAULT_MAX_ITERATIONS
from kinetic_sdk.agent.classifier import DefaultClassifier
from kinetic_sdk.conversation.state import ConversationState
from kinetic_sdk.event.bus import EventBus
from kinetic_sdk.llm.client import AsyncLLMClient
from kinetic_sdk.security.audit import InMemoryAuditLogger
from kinetic_sdk.security.policy import AllowListPolicy
from kinetic_sdk.tool.base import Tool, ToolResult


class AsyncAgent:
    def __init__(self, llm, tools=None, state=None, *, event_bus=None, classifier=None,
                 max_iterations=None, context_manager=None, model_context_limit=None,
                 permission_policy=None, audit_logger=None, observability_logger=None,
                 hooks=None, **_: Any) -> None:
        self.llm = llm
        self.state = state if state is not None else ConversationState()
        self.conversation = self.state
        self.event_bus = event_bus if event_bus is not None else EventBus()
        self.classifier = classifier if classifier is not None else DefaultClassifier()
        self.permission_policy = permission_policy or AllowListPolicy()
        self.audit_logger = audit_logger or InMemoryAuditLogger()
        self.hooks = hooks
        self._tools = {getattr(t, "name", ""): t for t in (tools or [])}
        self._max_iterations_override = max_iterations
        self.context_manager = context_manager
        self.model_context_limit = model_context_limit
        self.structured_output = None
        self._cancelled = asyncio.Event()

    async def cancel(self) -> None:
        self._cancelled.set()

    async def run(self, user_message: str, *, output_schema=None, **_: Any) -> str:
        if isinstance(self.llm, AsyncLLMClient):
            return await self._run_async(user_message, output_schema)
        # Bridge sync agent qua thread cho đơn giản.
        sync = Agent(
            llm=self.llm, tools=list(self._tools.values()), state=self.state,
            event_bus=self.event_bus, classifier=self.classifier,
            max_iterations=self._max_iterations_override,
            permission_policy=self.permission_policy, audit_logger=self.audit_logger,
            hooks=self.hooks,
        )
        return await asyncio.to_thread(sync.run, user_message)

    async def _run_async(self, user_message: str, output_schema) -> str:
        messages = [dict(m) for m in self.state.messages]
        messages.append({"role": "user", "content": user_message})
        schemas = [t.to_schema() for t in self._tools.values()]
        max_iter = self._max_iterations_override or DEFAULT_MAX_ITERATIONS
        last = ""
        for _ in range(max_iter):
            if self._cancelled.is_set():
                break
            resp = await self.llm.chat(messages, tools=schemas, system=self.state.system_prompt or "")
            if resp.content:
                last = resp.content
            if not resp.tool_calls:
                break
            for tc in resp.tool_calls:
                messages.append({
                    "role": "assistant", "content": None,
                    "tool_calls": [{"id": tc.id or tc.name, "type": "function",
                                    "function": {"name": tc.name, "arguments": tc.arguments}}],
                })
                await self._execute_async_one(messages, tc.name, tc.arguments)
        if output_schema is not None:
            try:
                self.structured_output = json.loads(last)
            except (json.JSONDecodeError, TypeError):
                self.structured_output = None
        return last

    async def _execute_async_one(self, messages, name, args) -> None:
        tool = self._tools.get(name)
        if tool is None:
            out = "Tool không tồn tại: " + name
        else:
            decision = self.permission_policy.check(name, args)
            if not decision.allowed:
                out = "Bị từ chối: " + (decision.reason or "")
            else:
                try:
                    result = await tool.execute_async(**args)
                except Exception as exc:  # noqa: BLE001
                    result = ToolResult(error=f"{type(exc).__name__}: {exc}")
                out = result.output if result.error is None else result.error
        messages.append({"role": "tool", "tool_call_id": name,
                         "content": out if isinstance(out, str) else json.dumps(out, ensure_ascii=False, default=str)})