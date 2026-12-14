# GD Composer — Geometry Dash Extreme Demon Mod (pure-logic + backend)

Lõi logic thuần (C++20) + Python backend cho mod Geometry Dash (Geode SDK):
tự sinh map Extreme Demon chơi được và bot tự chơi bằng cảm biến 2 tia.

> **Phạm vi repo này chỉ là phần logic lõi + backend, KHÔNG gồm UI
> Geode/Cocos/ImGui** (phần giao diện xử lý riêng).

## Cấu trúc

```
backend/       Python 3.11+, FastAPI, litellm, pydantic, pytest
  providers.json     7 nhà cung cấp AI (openrouter/gemini/openai/groq/deepseek/ollama/custom)
  llm_client.py      wrapper litellm (đa provider), config.json (.gitignore), test kết nối
  compiler.py        core: validate_sequence, auto Group ID, màu/z-layer, compile_sequence
  compiler_phase.py  4 pha: planner/layout/fx/compile + tool subclasses
  agent.py           luồng 4 pha Planner -> LayoutAgent -> FXAgent (subagent)
  server.py          FastAPI 127.0.0.1:8000 (GET /providers, POST /config, /config/test, /chat)
  prefabs/           kho mẫu cube/ship/wave + trigger Move/Pulse/Alpha/Camera
  kinetic_sdk/       vendor tối thiểu module `subagent` (Kinetic SDK) + deps để chạy
  tests/             pytest
mod_logic/       C++20 thuần cho Geode v5+
  ai_client.hpp/cpp  HTTP async (geode::utils::web::WebRequest + matjson)
  spawner.hpp/cpp    JSON {objects,triggers} -> chuỗi GD object / spawn lệnh / hitbox
  raycast_bot.hpp/cpp Slab AABB + 2 tia ±45°, shouldHoldButton Wave/Ship/Cube
  tests/             unit test độc lập (make test)
```

## API (contract — mod_logic gọi)

| Method | Path | Mô tả |
| --- | --- | --- |
| GET | `/providers` | danh sách nhà cung cấp AI |
| POST | `/config` | lưu cấu hình LLM |
| POST | `/config/test` | test kết nối |
| POST | `/chat` | `{prompt, cursor_x, theme, history}` → `{reply_vi, objects, triggers}` |

`/chat` chạy luồng 4 pha (Planner → LayoutAgent → FXAgent) và trả JSON phẳng
mà `SpawnLevel::from_json` (bên mod_logic) đọc trực tiếp.

## Chạy

```bash
cd backend && pip install -r requirements.txt
uvicorn server:app --host 127.0.0.1 --port 8000
```

## Test

```bash
cd backend && python -m pytest -q        # 44 tests
cd mod_logic/tests && make test           # raycast 35 + spawner 19 checks
```
