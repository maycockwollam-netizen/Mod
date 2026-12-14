"""Test AI Composer 4 pha (Planner -> LayoutAgent -> FXAgent) — dùng Fake LLM."""

from __future__ import annotations

import asyncio
import json

import pytest

from agent import GDSubagentComposer, _default_plan, _extract_json
from compiler import PrefabLibrary
from compiler_phase import (
    SectionFxMap,
    SectionLayout,
    inject_section_fx,
    plan_level_sections,
    repair_sections,
    validate_and_simulate,
)
from conftest import FakeLLM

VI_DIACRITICS = "ạảấầđĐữứơ"


def has_vi_pitch_marks(text: str) -> bool:
    return any(ch in VI_DIACRITICS for ch in text)


GOOD_LAYOUT = {
    "sections": [
        {"section_id": "s1", "prefab_ids": ["cube_1x_ground_spikes"]},
        {"section_id": "s2", "prefab_ids": ["cube_2x_jump_hops"]},
        {"section_id": "s3", "prefab_ids": ["ship_1x_slalom"]},
        {"section_id": "s4", "prefab_ids": ["cube_3x_platform_hops"]},
        {"section_id": "s5", "prefab_ids": ["wave_2x_spike_field"]},
    ]
}
BAD_LAYOUT = json.loads(json.dumps(GOOD_LAYOUT))
BAD_LAYOUT["sections"][0]["prefab_ids"] = ["cube_1x_ground_spikes", "cube_1x_ground_spikes"]


def build_script() -> list[dict]:
    """Kịch bản đầy đủ: plan -> validate lỗi -> validate lại -> layout -> fx."""
    return [
        {"kind": "tool", "id": "c1", "name": "plan_sections",
         "args": {"total_seconds": 120, "target_difficulty": "extreme", "bpm": 128}},
        {"kind": "text", "content": "Đã plan xong."},
        {"kind": "tool", "id": "c2", "name": "validate_and_simulate",
         "args": {"sections_json": json.dumps(BAD_LAYOUT)}},
        {"kind": "tool", "id": "c3", "name": "validate_and_simulate",
         "args": {"sections_json": json.dumps(GOOD_LAYOUT)}},
        {"kind": "text", "content": json.dumps(GOOD_LAYOUT)},
        {"kind": "tool", "id": "c4", "name": "inject_section_fx",
         "args": {"section_id": "s1", "beat_interval": 4, "pulse_palette": "dark_blue"}},
        {"kind": "text", "content": "FX xong."},
    ]


def test_compose_full_4phase_flow(library):
    fake = FakeLLM(build_script())
    result = asyncio.run(GDSubagentComposer(fake, library=library).compose(
        "Tạo map 120 giây extreme demon", cursor_x=0.0))
    assert result.reply_vi and has_vi_pitch_marks(result.reply_vi)
    assert result.objects, "phải có object"
    assert result.triggers, "phải có trigger"
    assert len(result.segments) == 5
    # 4 pha: plan_sections, validate (lỗi) + validate (ok), inject_section_fx
    tool_names = []
    for msgs in fake.calls:
        for m in msgs:
            if m.get("role") == "assistant" and m.get("tool_calls"):
                tool_names.append(m["tool_calls"][0]["function"]["name"])
    assert "plan_sections" in tool_names
    assert "validate_and_simulate" in tool_names  # LayoutAgent validate + tự sửa
    assert "inject_section_fx" in tool_names
    assert result.prefabs[0] == "cube_1x_ground_spikes"


def test_compose_layout_self_healing_uses_two_validations(library):
    """Kịch bản validate fail trước -> pass sau, LayoutAgent tự sửa."""
    fake = FakeLLM(build_script())
    asyncio.run(GDSubagentComposer(fake, library=library).compose("map", cursor_x=0.0))
    validates = []
    for msgs in fake.calls:
        for m in msgs:
            if m.get("role") == "assistant" and m.get("tool_calls"):
                f = m["tool_calls"][0]["function"]
                if f["name"] == "validate_and_simulate":
                    validates.append(f["arguments"]["sections_json"])
    # lịch sử gửi lại nên dedupe liên tiếp -> các lượt KHÁC nhau thực thi
    unique = [v for i, v in enumerate(validates) if i == 0 or validates[i - 1] != v]
    assert len(unique) >= 2, "LayoutAgent phải validate >= 2 lượt (fail rồi pass)"
    first = json.loads(unique[0])
    second = json.loads(unique[1])
    assert first["sections"][0]["prefab_ids"][0] == second["sections"][0]["prefab_ids"][0]


# --------------------------------------------------------------------------- #
# Logic thuần các pha
# --------------------------------------------------------------------------- #
def test_plan_sections_deterministic():
    plan = plan_level_sections(120, "extreme", 128)
    assert [s.phase for s in plan.sections] == ["Intro", "Build-up", "Drop 1", "Break", "Final Drop"]
    assert sum(s.duration_seconds for s in plan.sections) == pytest.approx(120.0)
    assert plan.sections[-1].mode == "wave" and plan.sections[-1].speed == "4x"


def test_default_plan_from_prompt():
    plan = _default_plan("làm 90 giây nhé")
    assert plan.total_seconds == 90.0
    plan2 = _default_plan("không có số")
    assert plan2.total_seconds == 120.0


def test_validate_and_simulate_detects_consecutive_duplicate(library):
    sim = validate_and_simulate(BAD_LAYOUT, library=library)
    assert sim["ok"] is False
    assert any("lặp liên tiếp" in i["message"] for i in sim["issues"])


def test_repair_sections_removes_duplicates(library):
    layout, summary = repair_sections(BAD_LAYOUT, library=library)
    assert summary["ok"] is True
    assert layout.sections[0].prefab_ids == ["cube_1x_ground_spikes"]


def test_inject_section_fx_roles():
    fx = inject_section_fx("s1", beat_interval=4, pulse_palette="blood_red", cam_effects={"zoom": 1.05})
    assert fx.section_id == "s1"
    targets = {item.target for item in fx.fx}
    assert {"outline", "hazard", "deco"} <= targets
    assert any(i.type == "camera" for i in fx.fx)
    assert any(i.params.get("color") for i in fx.fx if i.type == "pulse")


def test_extract_json_plain():
    out = _extract_json('trả về {"a": 1} rồi thôi')
    assert out == {"a": 1}


def test_compose_falls_back_when_llm_broken(library):
    """LLM ném exception (mất mạng/key) -> vẫn trả level từ fallback default."""

    class BrokenLLM:
        def __init__(self):
            self.model = "m"

        def chat(self, messages, tools=None, system=None, **kw):
            raise ConnectionError("hết mạng")

    result = asyncio.run(GDSubagentComposer(BrokenLLM(), library=library).compose(
        "soạn map", cursor_x=0.0))
    assert result.objects, "vẫn có object fallback"
    assert result.triggers
    assert has_vi_pitch_marks(result.reply_vi)
    assert len(result.segments) == 5
