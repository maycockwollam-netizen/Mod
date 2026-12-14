"""Xác minh JSON đầu ra khớp 100% với SpawnLevel::from_json bên mod_logic.

Chạy binary C++ ``build/spawner_from_stdin`` (đã `make` ở mod_logic/tests) trên
chính JSON mà server/compiler sinh ra, so sánh object/trigger count. Nếu chưa
build C++ test thì bỏ qua (skip).
"""

from __future__ import annotations

import json
import re
import shutil
import subprocess
from pathlib import Path

import pytest

from compiler import CompiledLevel, compile_sequence
from compiler_phase import (
    SectionFxMap,
    SectionLayout,
    compile_plan,
    plan_level_sections,
)

BACKEND = Path(__file__).resolve().parent.parent
CLI = BACKEND.parent / "mod_logic" / "tests" / "build" / "spawner_from_stdin"


def _compile_json() -> dict:
    plan = plan_level_sections(120, "extreme", 128)
    layout = SectionLayout(sections=[
        {"section_id": "s1", "prefab_ids": ["cube_1x_ground_spikes"]},
        {"section_id": "s2", "prefab_ids": ["cube_2x_jump_hops"]},
        {"section_id": "s3", "prefab_ids": ["ship_1x_slalom"]},
        {"section_id": "s4", "prefab_ids": ["cube_3x_platform_hops"]},
        {"section_id": "s5", "prefab_ids": ["wave_2x_spike_field"]},
    ])
    fx = SectionFxMap(sections=[
        {"section_id": "s1", "beat_interval": 4, "pulse_palette": "dark_blue",
         "cam_effects": {"enabled": True}},
        {"section_id": "s2", "beat_interval": 4, "pulse_palette": "blood_red",
         "cam_effects": {"enabled": True}},
    ])
    level = compile_plan(plan, layout, fx)
    return {
        "objects": [o.model_dump() for o in level.objects],
        "triggers": [t.model_dump() for t in level.triggers],
    }


def test_objects_schema_matches_cpp_from_json():
    """Trường schema phải đúng cái SpawnLevel::from_json đọc ở C++."""
    data = _compile_json()
    obj_keys = {"id", "x", "y", "rot", "z_layer", "z_order",
                "color_role", "color_channel", "opacity", "group", "collision"}
    trig_keys = {"type", "x", "y", "target_group", "params"}
    assert data["objects"]
    for obj in data["objects"]:
        assert set(obj) == obj_keys, f"object thiếu/thừa trường: {sorted(set(obj) ^ obj_keys)}"
    for trig in data["triggers"]:
        assert set(trig) == trig_keys, f"trigger thiếu/thừa trường: {sorted(set(trig) ^ trig_keys)}"
    # Có FX trigger (pulse/alpha/camera) do FXAgent đóng góp
    types = {t["type"] for t in data["triggers"]}
    assert "pulse" in types and "camera" in types


@pytest.mark.skipif(
    not CLI.exists(),
    reason="C++ spawner chưa build (chạy `make -C mod_logic/tests`)",
)
def test_cpp_spawner_parses_output():
    data = _compile_json()
    proc = subprocess.run(
        [str(CLI)], input=json.dumps(data), capture_output=True, text=True, timeout=30,
    )
    assert proc.returncode == 0, f"stderr: {proc.stderr}"
    m = re.match(r"objects=(\d+) triggers=(\d+) obstacles=(\d+) hazards=(\d+)", proc.stdout.strip())
    assert m, f"output lạ: {proc.stdout!r}"
    objects, triggers, obstacles, hazards = map(int, m.groups())
    assert objects == len(data["objects"])
    assert triggers == len(data["triggers"])
    assert obstacles > 0 and obstacles <= objects
    assert hazards >= 0