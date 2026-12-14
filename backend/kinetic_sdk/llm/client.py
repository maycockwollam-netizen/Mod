"""LLM client interface + litellm-backed implementation (compat, GD backend).

``LLMClient`` is the abstract interface the vendored ``subagent`` propagates.
``LiteLLMClient`` wraps the ``litellm`` library so one class reaches every
provider the GD backend supports (openrouter, gemini, openai, groq, deepseek,
ollama, custom) via ``model`` + ``api_key`` + ``base_url`` from ``config.json``.

Tool schemas and messages use a simple OpenAI-compatible shape; the agent
loop passes ``system`` separately. ``litellm`` is imported lazily so the
module stays importable without it (same rule as the SDK core).
"""

from __future__ import annotations

import json
from abc import ABC, abstractmethod
from typing import Any, Iterator

from kinetic_sdk.llm.models import (
    LLMResponse,
    Message,
    StreamEvent,
    ToolCall,
)

__all__ = [
    "LLMClient",
    "LiteLLMClient",
    "AsyncLLMClient",
    "LLMResponse",
    "Message",
    "StreamEvent",
    "ToolCall",
]


class LLMClient(ABC):
    """Abstract interface every provider implementation must satisfy."""

    model: str

    @abstractmethod
    def chat(
        self,
        messages: list[Message],
        tools: list[dict[str, Any]] | None = None,
        system: str | None = None,
        **kwargs: Any,
    ) -> LLMResponse:
        """Chạy một lượt chat và trả về :class:`LLMResponse`."""

    def chat_stream(self, messages, tools=None, system=None, **kwargs) -> Iterator[StreamEvent]:
        raise NotImplementedError(f"{type(self).__name__} does not support streaming")


def _normalise_content(content: Any) -> str:
    """Ép content (str hoặc list block Anthropic) về chuỗi văn bản/JSON."""
    if content is None:
        return ""
    if isinstance(content, str):
        return content
    if isinstance(content, (list, tuple)):
        parts = []
        for block in content:
            if isinstance(block, dict):
                kind = block.get("type")
                if kind == "text":
                    parts.append(str(block.get("text", "")))
                elif kind == "tool_use":
                    parts.append(
                        json.dumps(
                            {
                                "tool_use": block.get("name"),
                                "input": block.get("input", {}),
                            },
                            ensure_ascii=False,
                        )
                    )
                elif kind == "tool_result":
                    parts.append(str(block.get("content", "")))
                else:
                    parts.append(json.dumps(block, ensure_ascii=False, default=str))
            else:
                parts.append(str(block))
        return "\n".join(parts)
    return json.dumps(content, ensure_ascii=False, default=str)


def _is_openai_tool(tool: dict[str, Any]) -> bool:
    return tool.get("type") == "function" or "function" in tool


def translate_tool(tool: dict[str, Any]) -> dict[str, Any]:
    """Chuyển schema Anthropic {name,description,input_schema} -> litellm."""
    if _is_openai_tool(tool):
        return tool
    return {
        "type": "function",
        "function": {
            "name": tool.get("name", ""),
            "description": tool.get("description", ""),
            "parameters": tool.get("input_schema", {"type": "object"}),
        },
    }


def translate_messages(messages: list[Message]) -> list[dict[str, Any]]:
    """Chuẩn hoá messages sang dạng chat-completion (content là chuỗi)."""
    out: list[dict[str, Any]] = []
    for msg in messages:
        role = msg.get("role", "user")
        if role == "tool":
            # content có thể là block tool_result -> giữ chuỗi
            content = _normalise_content(msg.get("content"))
            out.append(
                {
                    "role": "tool",
                    "tool_call_id": msg.get("tool_call_id", ""),
                    "content": content,
                }
            )
            continue
        if role == "assistant" and msg.get("tool_calls"):
            out.append(
                {
                    "role": "assistant",
                    "content": _normalise_content(msg.get("content")) or None,
                    "tool_calls": [
                        {
                            "id": tc.get("id", ""),
                            "type": "function",
                            "function": {
                                "name": tc.get("name", ""),
                                "arguments": _dump_arguments(tc.get("arguments")),
                            },
                        }
                        for tc in msg["tool_calls"]
                    ],
                }
            )
            continue
        out.append(
            {"role": role, "content": _normalise_content(msg.get("content"))}
        )
    return out


def _dump_arguments(arguments: Any) -> str:
    if isinstance(arguments, str):
        return arguments
    return json.dumps(arguments, ensure_ascii=False)


class LiteLLMClient(LLMClient):
    """Client litellm — đa nhà cung cấp qua model/api_key/base_url."""

    def __init__(
        self,
        model: str,
        api_key: str | None = None,
        api_base: str | None = None,
        max_tokens: int = 2048,
        temperature: float = 0.7,
        timeout: float = 60.0,
    ) -> None:
        self.model = model
        self.api_key = api_key
        self.api_base = (api_base or "").rstrip("/") or None
        self.max_tokens = max_tokens
        self.temperature = temperature
        self.timeout = timeout
        self._litellm = None

    def _import_litellm(self):
        if self._litellm is None:
            import litellm  # lazy — giữ module import được khi không có litellm

            self._litellm = litellm
        return self._litellm

    def chat(self, messages, tools=None, system=None, **kwargs) -> LLMResponse:
        lm = self._import_litellm()
        msgs = [] if not system else [{"role": "system", "content": system}]
        msgs += translate_messages(messages)
        lm_tools = [translate_tool(t) for t in tools] if tools else None

        call_kwargs: dict[str, Any] = {
            "model": self.model,
            "messages": msgs,
            "max_tokens": kwargs.pop("max_tokens", self.max_tokens),
            "temperature": kwargs.pop("temperature", self.temperature),
            "request_timeout": kwargs.pop("request_timeout", self.timeout),
        }
        if lm_tools:
            call_kwargs["tools"] = lm_tools
        if self.api_key:
            call_kwargs["api_key"] = kwargs.pop("api_key", self.api_key)
        if self.api_base:
            call_kwargs["api_base"] = kwargs.pop(
                "api_base", kwargs.pop("api_base", self.api_base)
            )
        call_kwargs.update(kwargs)

        resp = lm.completion(**call_kwargs)
        return self._parse_response(resp)

    def chat_stream(self, messages, tools=None, system=None, **kwargs) -> Iterator[StreamEvent]:
        # Backend dùng chat() (không stream) cho pipeline; trả done cho đủ hợp đồng.
        response = self.chat(messages, tools=tools, system=system, **kwargs)
        if response.content:
            yield StreamEvent(type="text", delta=response.content)
        for tc in response.tool_calls:
            yield StreamEvent(type="tool_call", delta=tc)
        yield StreamEvent(type="done", delta=response)

    @staticmethod
    def _parse_response(resp: Any) -> LLMResponse:
        choice = resp.choices[0]
        message = choice.message
        tool_calls: list[ToolCall] = []
        content_blocks = getattr(message, "content", None) or ""
        if isinstance(content_blocks, list):
            text = "".join(
                b.get("text", "") for b in content_blocks if isinstance(b, dict) and b.get("type") == "text"
            )
        else:
            text = content_blocks or ""
        for tc in getattr(message, "tool_calls", []) or []:
            raw = tc.function.arguments or "{}"
            try:
                parsed = json.loads(raw)
            except json.JSONDecodeError:
                parsed = {"_raw": raw}
            tool_calls.append(
                ToolCall(id=tc.id, name=tc.function.name, arguments=parsed)
            )
        usage = {}
        if getattr(resp, "usage", None):
            u = resp.usage
            usage = {
                "input_tokens": int(getattr(u, "prompt_tokens", 0) or 0),
                "output_tokens": int(getattr(u, "completion_tokens", 0) or 0),
            }
        return LLMResponse(
            content=text,
            tool_calls=tool_calls,
            stop_reason=getattr(choice, "finish_reason", None),
            usage=usage,
            raw=resp,
        )

    def close(self) -> None:
        self._litellm = None


class AsyncLLMClient(ABC):
    """Interface bất đồng bộ (minimal, cho compat async subagent)."""

    model: str

    @abstractmethod
    async def chat(self, messages, tools=None, system=None, **kwargs) -> LLMResponse:
        raise NotImplementedError