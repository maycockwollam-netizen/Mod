"""Helpers dùng chung cho test backend — không gọi LLM thật."""

from __future__ import annotations

from typing import Any

import pytest

from compiler import PrefabLibrary
from kinetic_sdk.llm.client import LLMClient, LLMResponse, ToolCall


class FakeLLM(LLMClient):
    """LLM giả kịch bản (kiểu Scripted):
      * {"kind": "text", "content": str}
      * {"kind": "tool", "id", "name", "args": dict} -> tool call.
    Tương thích kinetic LLMClient (dùng cho guard/agent loop).
    """

    model = "fake/model"

    def __init__(self, script: list[dict[str, Any]]) -> None:
        self.script = list(script)
        self.calls: list[list[dict]] = []

    def chat(self, messages, tools=None, system=None, **kwargs) -> LLMResponse:
        self.calls.append([dict(m) for m in messages])
        spec = self.script.pop(0)
        if spec["kind"] == "text":
            return LLMResponse(content=spec["content"], tool_calls=[],
                               usage={"input_tokens": 1, "output_tokens": 1})
        return LLMResponse(
            content="",
            tool_calls=[ToolCall(id=spec["id"], name=spec["name"], arguments=dict(spec["args"]))],
            usage={"input_tokens": 1, "output_tokens": 1},
        )


@pytest.fixture
def library() -> PrefabLibrary:
    return PrefabLibrary()


@pytest.fixture
def make_fake():
    return FakeLLM
