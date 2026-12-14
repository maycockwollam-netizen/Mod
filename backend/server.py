"""FastAPI server — 127.0.0.1:8000.

Endpoints:
  GET  /providers       danh sách nhà cung cấp AI
  POST /config          lưu cấu hình LLM ra config.json
  POST /config/test     test kết nối
  POST /chat            {prompt, cursor_x, theme, history} -> {reply_vi, objects, triggers}

Contract KHÔNG đổi so với mod_logic. Nội bộ chạy luồng 4 pha (Planner ->
LayoutAgent-> FXAgent) dùng module subagent vendor + litellm.
"""

from __future__ import annotations

from typing import Any, Literal

from fastapi import FastAPI, HTTPException
from pydantic import BaseModel, Field

from agent import GDSubagentComposer, PhaseResult, build_composer
from compiler import PrefabLibrary
from llm_client import ConnectionTestResult, LLMClient, load_providers

app = FastAPI(title="GD Composer Backend", version="0.2.0")

_current_client: LLMClient | None = None


def current_client() -> LLMClient:
    global _current_client
    if _current_client is None:
        try:
            _current_client = LLMClient.load_config()
        except Exception:  # noqa: BLE001
            _current_client = LLMClient()
    return _current_client


class ConfigBody(BaseModel):
    provider: str
    api_key: str = ""
    base_url: str | None = None
    model: str | None = None


class ConfigTestBody(BaseModel):
    provider: str | None = None
    api_key: str | None = None
    base_url: str | None = None
    model: str | None = None
    prompt: str = "Hãy trả lời: OK"


class ChatMessage(BaseModel):
    role: Literal["user", "assistant"]
    content: str


class ChatBody(BaseModel):
    prompt: str = Field(min_length=1)
    cursor_x: float = 0.0
    theme: str = "dark"
    history: list[ChatMessage] = Field(default_factory=list)


class ChatResponse(BaseModel):
    reply_vi: str
    objects: list[dict[str, Any]] = Field(default_factory=list)
    triggers: list[dict[str, Any]] = Field(default_factory=list)
    segments: list[dict[str, Any]] = Field(default_factory=list)
    prefabs: list[str] = Field(default_factory=list)


# --------------------------------------------------------------------------- #
@app.get("/providers")
def get_providers() -> dict[str, Any]:
    return {"providers": load_providers()}


@app.post("/config")
def set_config(body: ConfigBody) -> dict[str, Any]:
    try:
        client = LLMClient(
            provider=body.provider,
            api_key=body.api_key,
            base_url=body.base_url,
            model=body.model,
        )
    except ValueError as exc:
        raise HTTPException(status_code=400, detail=str(exc)) from exc
    path = client.save_config()
    global _current_client
    _current_client = client
    return {
        "ok": True,
        "config": client.to_config().model_dump(),
        "saved_to": str(path),
    }


@app.post("/config/test")
async def test_config(body: ConfigTestBody) -> ConnectionTestResult:
    if body.provider:
        try:
            client = LLMClient(
                provider=body.provider,
                api_key=body.api_key,
                base_url=body.base_url,
                model=body.model,
            )
        except ValueError as exc:
            raise HTTPException(status_code=400, detail=str(exc)) from exc
    else:
        client = current_client()
    try:
        return await client.test_connection(body.prompt)
    finally:
        if body.provider:
            client.close()


@app.post("/chat")
async def chat(body: ChatBody) -> ChatResponse:
    composed: PhaseResult = await _compose(body)
    return _to_response(composed)


# --------------------------------------------------------------------------- #
async def _compose(body: ChatBody) -> PhaseResult:
    composer = build_composer(current_client())
    history = [m.model_dump() for m in body.history]
    return await composer.compose(
        body.prompt, cursor_x=body.cursor_x, theme=body.theme, history=history
    )


def _to_response(composed: PhaseResult) -> ChatResponse:
    return ChatResponse(
        reply_vi=composed.reply_vi,
        objects=[o.model_dump() for o in composed.objects],
        triggers=[t.model_dump() for t in composed.triggers],
        segments=[s.model_dump() for s in composed.segments],
        prefabs=composed.prefabs,
    )


def build_agent(llm, library: PrefabLibrary | None = None) -> GDSubagentComposer:
    return build_composer(llm, library=library)
