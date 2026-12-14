"""Provider-neutral LLM data models (compat, GD backend).

Compact port of the SDK ``llm.models`` surface that the vendored
``subagent`` module needs. ``Message`` is a simple dict; ``ToolCall``,
``LLMResponse`` and ``StreamEvent`` keep the same attribute contract the
sub-agent guard relies on (``response.tool_calls`` each with ``.name`` /
``.arguments``, ``response.usage``, ``event.type`` / ``event.delta``).
"""

from __future__ import annotations

import re
from dataclasses import dataclass, field
from typing import Any, Literal, get_args

Role = Literal["system", "user", "assistant", "tool"]
LLMErrorCategory = Literal[
    "transient", "context_overflow", "auth", "quota", "content_policy", "invalid", "unknown"
]
_LLM_ERROR_CATEGORIES = frozenset(get_args(LLMErrorCategory))

_CONTEXT_OVERFLOW_RE = re.compile(
    r"context window|context length|context limit|too long|maximum length|token limit|"
    r"too many tokens|prompt is too large", re.IGNORECASE,
)


def classify_llm_error(exc: Exception) -> LLMErrorCategory:
    wrapped = getattr(exc, "category", None)
    if wrapped in _LLM_ERROR_CATEGORIES:
        return wrapped  # type: ignore[return-value]
    status = getattr(exc, "status_code", None)
    text = f"{type(exc).__name__}: {exc}".lower()
    if isinstance(status, int):
        if status in (408, 409, 429) or status >= 500:
            return "transient"
        if status == 401:
            return "auth"
        if _CONTEXT_OVERFLOW_RE.search(text):
            return "context_overflow"
    if _CONTEXT_OVERFLOW_RE.search(text):
        return "context_overflow"
    return "unknown"


#: Một message trong lịch sử hội thoại, dạng OpenAI-compatible đơn giản.
Message = dict[str, Any]


@dataclass
class ToolCall:
    id: str
    name: str
    arguments: dict[str, Any] = field(default_factory=dict)


@dataclass
class LLMResponse:
    content: str = ""
    tool_calls: list[ToolCall] = field(default_factory=list)
    stop_reason: str | None = None
    usage: dict[str, Any] = field(default_factory=dict)
    raw: Any = None


@dataclass
class StreamEvent:
    type: Literal["text", "tool_call", "done"]
    delta: str | ToolCall | LLMResponse | None = None