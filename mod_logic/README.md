# GD Composer — mod_logic (C++20 thuần)

Phần lõi C++20 cho mod Geode v5+: client gọi backend, spawner biên dịch
JSON → object GD, và bot raycast 2 tia. **KHÔNG chứa UI Geode/Cocos/ImGui.**

| File | Vai trò |
| --- | --- |
| `json.hpp` | JSON value tối giản (stdlib-only), có cầu nối `from_matjson` khi build trong mod Geode. |
| `ai_client.hpp/cpp` | HTTP bất đồng bộ: `geode::utils::web::WebRequest` + Task, gọi `/config`, `/config/test`, `/chat`. |
| `spawner.hpp/cpp` | `SpawnLevel::from_json` → chuỗi GD object / lệnh spawn / danh sách hitbox cho bot. |
| `raycast_bot.hpp/cpp` | Slab AABB + 2 tia ±45° + `shouldHoldButton` (Wave/Ship/Cube). |
| `tests/` | Unit test độc lập (không cần Geode). |

## Luồng dữ liệu

```
backend /chat (JSON phẳng {objects, triggers})
   → ai_client::chat()  (WebRequest async)
   → spawner::SpawnLevel::from_json(matjson->gd_json)
   → to_spawn_commands()  [ÁP DỤNG TRÊN MAIN THREAD]
   → to_obstacles()       → raycast_bot scan 2 tia → shouldHoldButton
```

`ai_client.cpp` chỉ biên dịch trong mod Geode (cần `<geode/utils/web.hpp>`,
`matjson`). `spawner` và `raycast_bot` thuần stdlib → test được độc lập bên
ngoài mod.

## Kill-thread / main-thread

Mọi hàm `spawner`/`raycast_bot` là **pure** (không chạm Cocos node). Bước
cuối — tạo `GameObject` trong `LevelEditorLayer` — **bắt buộc chạy trên main
thread** (GD chỉ an toàn khi sửa level từ main thread). `to_spawn_commands()`
trả lệnh văn bản để UI/game side apply; worker thread chỉ được dùng để gọi
backend và parse.

## Raycast bot

* Từ `(px, py)` bắn 2 tia `+45°` và `-45°` về phía trước.
* Chỉ quét hitbox có `x ∈ [px, px + lookahead]`.
* Trả `{dist_up, type_up, dist_down, type_down}` (`Hazard|Solid|Portal|None`).
* `shouldHoldButton`:
  * **Wave/Ship** (giữ = bay lên): cản dưới → giữ, cản trên → nhả, kẹp cả
    hai → né về phía có khoảng trống lớn hơn, trống → giữ nguyên trạng thái.
  * **Cube** (giữ = nhảy): gai phía trước trong cửa sổ nhảy → nhảy; trần/vật
    cản trên quá gần (`kCubeCeilingClearance`) → cấm nhảy (đập đầu).

Các hằng số `kDangerWindow`, `kCubeJumpWindow`, `kCubeCeilingClearance`,
`kLookaheadDefault` nằm trong `raycast_bot.hpp` — calibrate khi đo thực tế
trong editor.

## Chạy test độc lập

```bash
cd mod_logic/tests
make test
# raycast:  35 checks, 0 failures
# spawner:  19 checks, 0 failures
```

Test chỉ cần `g++` (C++20); không cần Geode headers.