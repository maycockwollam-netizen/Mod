"""LLM client wrapper — litellm, đa nhà cung cấp OpenAI-compatible.

`LLMClient` bọc ``kinetic_sdk.llm.client.LiteLLMClient`` (litellm) và là một
``kinetic_sdk.llm.client.LLMClient`` hợp lệ — tương thích vòng lặp Agent và
module subagent của Kinetic SDK (đã vendor). Cấu hình từ ``providers.json`` +
``config.json`` (đã bỏ vào .gitignore — chứa api_key).
"""

from __future__ import annotations

import asyncio
import json
import os
import time
from pathlib import Path
from typing import Any

from pydantic import BaseModel

from kinetic_sdk.llm.client import LiteLLMClient

BACKEND_DIR = Path(__file__).resolve().parent
PROVIDERS_PATH = BACKEND_DIR / "providers.json"
CONFIG_PATH = BACKEND_DIR / "config.json"

ProviderInfo = dict[str, Any]


class LLMConfig(BaseModel):
    """Cấu hình đang chọn (được lưu vào config.json)."""

    provider: str = "openrouter"
    api_key: str = ""
    base_url: str = ""
    model: str = ""


class ConnectionTestResult(BaseModel):
    ok: bool
    provider: str
    model: str
    base_url: str
    latency_ms: float | None = None
    reply: str = ""
    error: str = ""


def load_providers(path: Path | str = PROVIDERS_PATH) -> dict[str, ProviderInfo]:
    with open(path, encoding="utf-8") as fh:
        return json.load(fh)["providers"]


class LLMClient:
    """Wrapper litellm (kinetic_sdk.llm.client.LiteLLMClient) cho mọi provider.

    Là một ``LLMClient`` tương thích agent/subagent: ``.chat(messages, tools,
    system, ...)`` trả về ``kinetic_sdk.llm.LLMResponse``; model/api_key/base_url
    đọc từ config.
    """

    def __init__(
        self,
        provider: str = "openrouter",
        api_key: str | None = None,
        base_url: str | None = None,
        model: str | None = None,
        timeout: float = 60.0,
        max_tokens: int = 2048,
        providers_path: Path | str = PROVIDERS_PATH,
    ) -> None:
        providers = load_providers(providers_path)
        if provider not in providers:
            raise ValueError(
                f"Provider không tồn tại: {provider!r}. Có sẵn: {sorted(providers)}"
            )
        info = providers[provider]
        self.provider = provider
        self.base_url = (base_url or info["base_url"]).rstrip("/")
        self.model = model or info.get("default_model") or ""
        self.api_key = api_key or os.environ.get(f"GD_{provider.upper()}_API_KEY", "")
        if self.api_key == "" and provider not in ("ollama",):
            self.api_key = os.environ.get("OPENAI_API_KEY", "")
        self.timeout = timeout
        self.max_tokens = max_tokens
        self._inner = LiteLLMClient(
            model=self.model,
            api_key=self.api_key or None,
            api_base=self.base_url or None,
            max_tokens=max_tokens,
            timeout=timeout,
        )

    # ------------------------------------------------------------------ #
    def chat(self, messages, tools=None, system=None, **kwargs) -> Any:
        return self._inner.chat(messages, tools=tools, system=system, **kwargs)

    def close(self) -> None:
        self._inner.close()

    def to_config(self) -> LLMConfig:
        return LLMConfig(
            provider=self.provider,
            api_key=self.api_key,
            base_url=self.base_url,
            model=self.model,
        )

    def save_config(self, path: Path | str | None = None) -> Path:
        path = Path(path or CONFIG_PATH)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(
            json.dumps(self.to_config().model_dump(), ensure_ascii=False, indent=2),
            encoding="utf-8",
        )
        return path

    @classmethod
    def load_config(cls, path: Path | str | None = None) -> "LLMClient":
        path = Path(path or CONFIG_PATH)
        if not path.exists():
            return cls()
        cfg = LLMConfig.model_validate_json(path.read_text(encoding="utf-8"))
        return cls(
            provider=cfg.provider,
            api_key=cfg.api_key,
            base_url=cfg.base_url,
            model=cfg.model,
        )

    # ------------------------------------------------------------------ #
    async def test_connection(self, prompt: str = "Hãy trả lời: OK") -> ConnectionTestResult:
        if not self.model:
            return ConnectionTestResult(
                ok=False, provider=self.provider, model=self.model,
                base_url=self.base_url, error="Chưa đặt model cho provider này.",
            )
        start = time.perf_counter()
        try:
            result = await asyncio.to_thread(
                self.chat, [{"role": "user", "content": prompt}], None, None,
            )
            latency_ms = round((time.perf_counter() - start) * 1000, 1)
            return ConnectionTestResult(
                ok=True, provider=self.provider, model=self.model,
                base_url=self.base_url, latency_ms=latency_ms,
                reply=(result.content or "")[:200],
            )
        except Exception as exc:  # noqa: BLE001
            return ConnectionTestResult(
                ok=False, provider=self.provider, model=self.model,
                base_url=self.base_url, error=f"{type(exc).__name__}: {exc}",
            )


def build_litellm_client(config: LLMConfig, timeout: float = 60.0) -> LiteLLMClient:
    """Dựng kinetic litellm client trực tiếp từ LLMConfig (dùng cho agent)."""
    return LiteLLMClient(
        model=config.model,
        api_key=config.api_key or None,
        api_base=config.base_url or None,
        max_tokens=2048,
        timeout=timeout,
    )


async def _demo() -> None:
    client = LLMClient.load_config()
    result = await client.test_connection()
    print(result.model_dump_json(indent=2))
    await client.close()


if __name__ == "__main__":
    asyncio.run(_demo())
