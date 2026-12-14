"""Test FastAPI server — mock LLM, không mạng thật."""

from __future__ import annotations

import json

import pytest
from fastapi.testclient import TestClient

import llm_client
import server as server_module
from conftest import FakeLLM
from llm_client import ConnectionTestResult

client = TestClient(server_module.app)


def test_get_providers_lists_all():
    resp = client.get("/providers")
    assert resp.status_code == 200
    providers = resp.json()["providers"]
    assert set(providers) == {
        "openrouter", "gemini", "openai", "groq", "deepseek", "ollama", "custom",
    }
    assert providers["openrouter"]["base_url"] == "https://openrouter.ai/api/v1"
    assert providers["custom"]["base_url"] == ""


def test_config_save(tmp_path, monkeypatch):
    monkeypatch.setattr(llm_client, "CONFIG_PATH", tmp_path / "config.json")
    resp = client.post("/config", json={
        "provider": "openrouter", "api_key": "sk-test-123", "model": "test/model",
    })
    assert resp.status_code == 200
    assert resp.json()["ok"] is True
    saved = json.loads((tmp_path / "config.json").read_text())
    assert saved["provider"] == "openrouter"
    assert saved["model"] == "test/model"


def test_config_invalid_provider_rejected(tmp_path, monkeypatch):
    monkeypatch.setattr(llm_client, "CONFIG_PATH", tmp_path / "config.json")
    resp = client.post("/config", json={"provider": "khong-ton-tai"})
    assert resp.status_code == 400


def test_config_test_ok(monkeypatch):
    async def fake_test(self, prompt="Hãy trả lời: OK"):
        return ConnectionTestResult(
            ok=True, provider="ollama", model="qwen2.5",
            base_url="http://127.0.0.1:11434/v1", latency_ms=12.0, reply="OK",
        )

    monkeypatch.setattr(llm_client.LLMClient, "test_connection", fake_test)
    resp = client.post("/config/test", json={"provider": "ollama"})
    assert resp.status_code == 200
    assert resp.json()["ok"] is True


def test_config_test_failure_reported(monkeypatch):
    async def fake_test(self, prompt="Hãy trả lời: OK"):
        return ConnectionTestResult(
            ok=False, provider="openai", model="gpt-4o-mini",
            base_url="https://api.openai.com/v1", error="ConnectionError: hết mạng",
        )

    monkeypatch.setattr(llm_client.LLMClient, "test_connection", fake_test)
    resp = client.post("/config/test", json={"provider": "openai"})
    assert resp.status_code == 200
    assert resp.json()["ok"] is False


def test_chat_mock_flow(tmp_path, monkeypatch):
    """Giả LLM -> server chạy toàn bộ compile 4 pha, trả đúng contract."""

    def build_fake_script():
        good = {"sections": [
            {"section_id": "s1", "prefab_ids": ["cube_1x_ground_spikes"]},
            {"section_id": "s2", "prefab_ids": ["cube_2x_jump_hops"]},
            {"section_id": "s3", "prefab_ids": ["ship_1x_slalom"]},
            {"section_id": "s4", "prefab_ids": ["cube_3x_platform_hops"]},
            {"section_id": "s5", "prefab_ids": ["wave_2x_spike_field"]},
        ]}
        return [
            {"kind": "tool", "id": "c1", "name": "plan_sections",
             "args": {"total_seconds": 120, "target_difficulty": "extreme", "bpm": 128}},
            {"kind": "text", "content": "Đã plan."},
            {"kind": "tool", "id": "c2", "name": "validate_and_simulate",
             "args": {"sections_json": json.dumps(good)}},
            {"kind": "text", "content": json.dumps(good)},
            {"kind": "tool", "id": "c4", "name": "inject_section_fx",
             "args": {"section_id": "s1", "beat_interval": 4, "pulse_palette": "dark_blue"}},
            {"kind": "text", "content": "FX xong."},
        ]

    fake = FakeLLM(build_fake_script())
    monkeypatch.setattr(server_module, "current_client", lambda: fake)
    resp = client.post("/chat", json={
        "prompt": "Tạo map 120 giây extreme demon.", "cursor_x": 0.0,
        "theme": "dark", "history": [{"role": "user", "content": "câu trước"}],
    })
    assert resp.status_code == 200
    body = resp.json()
    assert body["reply_vi"]
    assert any(ch in body["reply_vi"] for ch in "ạảấầđĐữứ"), "reply_vi có dấu tiếng Việt"
    assert body["objects"] and body["triggers"]
    first = body["objects"][0]
    # schema phẳng KHỚP SpawnLevel::from_json bên mod_logic
    for key in ("id", "x", "y", "rot", "z_layer", "z_order",
                "color_role", "color_channel", "opacity", "group", "collision"):
        assert key in first, f"thiếu trường {key}"
    trig = body["triggers"][0]
    for key in ("type", "x", "y", "target_group", "params"):
        assert key in trig, f"trigger thiếu trường {key}"


def test_chat_prompt_missing():
    resp = client.post("/chat", json={"prompt": "", "cursor_x": 0.0, "theme": "dark"})
    assert resp.status_code == 422
