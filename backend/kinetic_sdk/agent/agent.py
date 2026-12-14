"""Lightweight Agent loop (compat, GD backend).

Đủ bề mặt interface mà module vendored ``subagent`` dùng:
  * constructor nhận ``llm/tools/state/event_bus/classifier/max_iterations/
    context_manager/model_context_limit/permission_policy/audit_logger/
    observability_logger/hooks``
  * thuộc tính ``.llm``, ``._tools`` (dict), ``.permission_policy``,
    ``.audit_logger``, ``.event_bus``, ``.classifier``, ``.hooks``,
    ``.context_manager``, ``.model_context_limit``, ``._max_iterations_override``,
    ``.structured_output``
  * phương thức ``.run(...)``, ``.cancel()``, ``.add_tool()``

Vòng lặp tool-calling dùng định dạng message OpenAI-compatible đơn giản,
tương thích với ``LiteLLMClient`` (kinetic_sdk.llm.client) và guard của
subagent (``_GuardedLLMClient``).
"""

from __future__ import annotations

import json
import threading
from typing import Any

from kinetic_sdk.agent.classifier import DefaultClassifier, TaskClassifier
from kinetic_sdk.agent.modes import AgentMode
from kinetic_sdk.conversation.state import ConversationState
from kinetic_sdk.event.bus import Event, EventBus
from kinetic_sdk.security.audit import InMemoryAuditLogger
from kinetic_sdk.security.policy import AllowListPolicy, PermissionPolicy
from kinetic_sdk.tool.base import Tool, ToolResult

DEFAULT_MAX_ITERATIONS = 25


class Agent:
    def __init__(
        self,
        llm,
        tools: list[Tool] | None = None,
        state: ConversationState | None = None,
        *,
        event_bus: EventBus | None = None,
        classifier: TaskClassifier | None = None,
        max_iterations: int | None = None,
        context_manager: Any = None,
        model_context_limit: int | None = None,
        permission_policy: PermissionPolicy | None = None,
        audit_logger: Any = None,
        observability_logger: Any = None,
        hooks: Any = None,
        **_: Any,
    ) -> None:
        self.llm = llm
        self._tools: dict[str, Tool] = {
            getattr(t, "name", ""): t for t in (tools or [])
        }
        self.state = state if state is not None else ConversationState()
        self.conversation = self.state
        self.event_bus = event_bus if event_bus is not None else EventBus()
        self.classifier = classifier if classifier is not None else DefaultClassifier()
        self._max_iterations_override = max_iterations
        self.context_manager = context_manager
        self.model_context_limit = model_context_limit
        self.permission_policy = (
            permission_policy if permission_policy is not None else AllowListPolicy()
        )
        self.audit_logger = audit_logger if audit_logger is not None else InMemoryAuditLogger()
        self.observability_logger = observability_logger
        self.hooks = hooks
        self.mode = AgentMode.MAX
        self.structured_output: Any = None
        self._cancelled = threading.Event()

    # ------------------------------------------------------------------ #
    def cancel(self) -> None:
        self._cancelled.set()

    def add_tool(self, tool: Tool) -> None:
        self._tools[tool.name] = tool

    def escalate(self) -> None:
        self.mode = AgentMode.MAX

    def _schemas(self) -> list[dict[str, Any]]:
        return [t.to_schema() for t in self._tools.values()]

    # ------------------------------------------------------------------ #
    def _execute_one(self, messages: list[dict[str, Any]], name: str, args: dict[str, Any]) -> None:
        tool = self._tools.get(name)
        if tool is None:
            result = ToolResult(error=f"Tool không tồn tại: {name}")
        else:
            decision = self.permission_policy.check(name, args)
            if not decision.allowed:
                reason = decision.reason or "bị từ chối bởi permission policy"
                result = ToolResult(error=f"Bị từ chối: {reason}")
            else:
                try:
                    result = tool.execute(**args)
                except Exception as exc:  # noqa: BLE001
                    result = ToolResult(error=f"{type(exc).__name__}: {exc}")
        output = result.output if result.error is None else result.error
        if result.error is not None:
            output = result.error
        messages.append(
            {
                "role": "tool",
                "tool_call_id": name,
                "content": output if isinstance(output, str) else json.dumps(output, ensure_ascii=False, default=str),
            }
        )

    def _call(self, messages: list[dict[str, Any]]) -> Any:
        resp = self.llm.chat(messages, tools=self._schemas(), system=self.state.system_prompt or "")
        return resp

    def run(self, user_message: str, *, output_schema: Any = None, stream: bool = False, **_: Any) -> str:
        """Chạy vòng lặp tool-calling, trả về final text của model."""
        self._cancelled.clear()
        messages: list[dict[str, Any]] = [dict(m) for m in self.state.messages]
        messages.append({"role": "user", "content": user_message})

        max_iter = self._max_iterations_override or DEFAULT_MAX_ITERATIONS
        last_text = ""
        for _ in range(max_iter):
            if self._cancelled.is_set():
                break
            response = self._call(messages)
            if response.content:
                last_text = response.content
            if not response.tool_calls:
                break
            for tc in response.tool_calls:
                messages.append(
                    {
                        "role": "assistant",
                        "content": None,
                        "tool_calls": [
                            {
                                "id": tc.id or tc.name,
                                "type": "function",
                                "function": {"name": tc.name, "arguments": tc.arguments},
                            }
                        ],
                    }
                )
                self._execute_one(messages, tc.name, tc.arguments)

        if output_schema is not None:
            self.structured_output = self._try_parse_output_schema(last_text)
        else:
            self.structured_output = None
        return last_text

    def _try_parse_output_schema(self, text: str) -> Any:
        try:
            return json.loads(text)
        except (json.JSONDecodeError, TypeError):
            return None