# GD Composer — Backend (Python)

Lõi logic thuần + backend cho mod Geometry Dash: biên dịch prefab thành map
Extreme Demon và giao tiếp với AI Composer qua `openai` AsyncOpenAI SDK.

> **Giới hạn:** module này KHÔNG chứa UI Geode/Cocos/ImGui — chỉ logic, dữ
> liệu, API. Phần UI do người dùng tự xử lý riêng.

## Thành phần

| File | Vai trò |
| --- | --- |
| `providers.json` | Cấu hình 7 nhà cung cấp AI (base_url + model mặc định). |
| `llm_client.py` | Wrapper `AsyncOpenAI` thống nhất; lưu config `config.json` (**.gitignore**); `test_connection()`. |
| `prefabs/*.json` | Kho mẫu khởi đầu: 3 cube, 2 ship, 3 wave + trigger Move/Pulse/Alpha/Camera. |
| `compiler.py` | Validate chuỗi, auto Group ID, ánh xạ màu/Z-layer, xuất JSON phẳng. |
| `agent.py` | AI Composer (Tool Calling: `search_prefabs`, `validate_sequence`), trả `reply_vi` tiếng Việt có dấu. |
| `server.py` | FastAPI `127.0.0.1:8000`. |
| `tests/` | Unit test (`pytest`). |

## Cài đặt

```bash
cd backend
pip install -r requirements.txt
```

## Chạy server

```bash
uvicorn server:app --host 127.0.0.1 --port 8000   # hoặc: python -m uvicorn ...
```

### Endpoint

| Method | Path | Mô tả |
| --- | --- | --- |
| GET | `/providers` | Danh sách nhà cung cấp AI. |
| POST | `/config` | Lưu cấu hình `{provider, api_key, base_url?, model?}` ra `config.json`. |
| POST | `/config/test` | Test kết nối cấu hình đã cho (hoặc đang dùng). |
| POST | `/chat` | `{prompt, cursor_x, theme, history}` → `{reply_vi, objects, triggers}`. |

`/chat` chạy vòng lặp Tool Calling: model gọi `search_prefabs` +
`validate_sequence`, tụ lại chuỗi hoàn chỉnh rồi `compile_sequence` biên dịch
thành mảng phẳng `objects`/`triggers` (toạ độ tuyệt đối, group/colour đã resolve).
Nếu LLM không khả dụng (mất mạng/thiếu key), server tự fallback chuỗi mẫu mặc
định và ghi rõ cảnh báo trong `reply_vi` — endpoint luôn trả về được.

## Chọn provider

```bash
curl -X POST http://127.0.0.1:8000/config \
  -H 'Content-Type: application/json' \
  -d '{"provider": "gemini", "api_key": "AIza..."}'
curl -X POST http://127.0.0.1:8000/config/test \
  -H 'Content-Type: application/json' \
  -d '{"provider": "gemini"}'
```

Hoặc dùng `LLMClient` trực tiếp:

```python
import asyncio
from llm_client import LLMClient

async def main():
    client = LLMClient.load_config()          # nạp config.json nếu có
    print((await client.test_connection()).model_dump_json(indent=2))
    await client.close()

asyncio.run(main())
```

## Quy ước thiết kế (compiler)

* **Auto Group ID:** mọi biến `"$G*"` được cấp `next_group_id++` **theo từng
  instance** — hai bản cùng prefab không bao giờ dùng chung group (trigger
  không bắn lẫn nhau).
* **Màu / Z-layer:** `outline` & `hazard` → z-layer cao (T1) kênh màu riêng
  tương phản; `fill` ở default; `deco` → z-layer thấp (B1) + opacity 35%.
* **An toàn lối đi:** `validate_sequence` kiểm tra liên tục Y
  (`abs(prev.exit_y - next.entry_y)`), corridor giao nhau, và `corridor_clearance_check`
  (hazard không được bịt kín cả chiều cao hành lang). Lệch Y quá ngưỡng →
  tự chèn cụm chuyển tiếp (`build_transition_prefab`).

## Test

```bash
cd backend
python -m pytest -q        # 31 tests
```