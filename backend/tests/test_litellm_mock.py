"""Test client litellm với litellm.completion bị mock (không mạng thật)."""

from __future__ import annotations

from types import SimpleNamespace

import pytest

import kinetic_sdk.llm.client as kclient
from llm_client import LLMConfig, LLMClient as BackendLLMClient, build_litellm_client


def _fake_completion(calls: dict):
    def fake(**kw):
        calls.update(kw)
        tc = SimpleNamespace(
            id="call-1",
            function=SimpleNamespace(
                name="search_prefabs",
                arguments='{"mode": "cube", "speed": "2x"}',
            ),
        )
        msg = SimpleNamespace(content="Trả về tiếng Việt.", tool_calls=[tc])
        choice = SimpleNamespace(message=msg, finish_reason="tool_calls")
        usage = SimpleNamespace(prompt_tokens=11, completion_tokens=7)
        return SimpleNamespace(choices=[choice], usage=usage)

    return fake


def test_litellm_client_mocked(monkeypatch):
    import litellm

    calls: dict = {}
    monkeypatch.setattr(litellm, "completion", _fake_completion(calls))

    client = kclient.LiteLLMClient(
        model="openrouter/openai/gpt-4o-mini",
        api_key="sk-x",
        api_base="https://openrouter.ai/api/v1",
    )
    resp = client.chat(
        [{"role": "user", "content": "chào"}],
        tools=[{"name": "search_prefabs", "description": "d",
                "input_schema": {"type": "object"}}],
        system="bạn",
    )
    assert resp.content == "Trả về tiếng Việt."
    assert len(resp.tool_calls) == 1
    assert resp.tool_calls[0].name == "search_prefabs"
    assert resp.tool_calls[0].arguments == {"mode": "cube", "speed": "2x"}
    assert resp.usage["input_tokens"] == 11
    assert calls["model"] == "openrouter/openai/gpt-4o-mini"
    assert calls["api_base"] == "https://openrouter.ai/api/v1"
    assert calls["api_key"] == "sk-x"
    assert calls["tools"][0]["function"]["name"] == "search_prefabs"


def test_translate_tool_and_messages():
    tool = kclient.translate_tool(
        {"name": "inspect_prefab", "description": "x",
         "input_schema": {"type": "object", "properties": {}}}
    )
    assert tool["type"] == "function"
    assert tool["function"]["parameters"]["type"] == "object"

    msgs = kclient.translate_messages([
        {"role": "user", "content": "a"},
        {"role": "assistant", "content": None, "tool_calls": [
            {"id": "c1", "name": "inspect_prefab", "arguments": {"prefab_id": "x"}},
        ]},
        {"role": "tool", "tool_call_id": "c1", "content": '{"ok": true}'},
    ])
    assert msgs[0]["content"] == "a"
    assert msgs[1]["tool_calls"][0]["function"]["arguments"] == '{"prefab_id": "x"}'
    assert msgs[2]["role"] == "tool"


def test_backend_llm_client_builds_litellm():
    cfg = LLMConfig(provider="openrouter", api_key="k", base_url="https://o/v1/",
                    model="openai/gpt-4o-mini")
    inner = build_litellm_client(cfg)
    assert inner.model == cfg.model
    assert inner.api_base == "https://o/v1"


def test_connection_test_async_uses_litellm(monkeypatch):
    """POST /config/test đường async: test_connection đọc từ client litellm."""
    import llm_client as lc

    class _Inner:
        def __init__(self):
            self.model = "m"

        def chat(self, messages, tools=None, system=None, **kw):
            return SimpleNamespace(content="OK", tool_calls=[])

    # Thay _inner để tránh litellm thật
    client = BackendLLMClient(provider="custom", model="m", api_key="x")
    client._inner = _Inner()
    result = lc.asyncio.run(client.test_connection("hi"))
    assert result.ok is True
    assert result.reply == "OK"
