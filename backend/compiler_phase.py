"""4 pha Extreme Demon: planner, layout, fx, compile tổng hợp.

Module MỚI (compiler_phase.py) chứa logic thuần của luồng nâng cấp:
  * Pha 1 Planner  -> plan_level_sections(...) + PlanSectionsTool
  * Pha 2 Layout   -> validate_and_simulate(...) + Search/InspectTool
  * Pha 3 FX       -> inject_section_fx(...) + InjectSectionFxTool
  * Pha 4 Tổng hợp -> compile_plan(...)

Các Tool subclass ``kinetic_sdk.tool.base.Tool`` để đi qua agent loop + subagent
(vendored từ Kinetic SDK) + AllowListPolicy.
"""

from __future__ import annotations

import json
from typing import Any, Literal

from pydantic import BaseModel, Field

from compiler import (
    CompiledLevel,
    CompiledTrigger,
    DEFAULT_LIBRARY,
    Prefab,
    PrefabLibrary,
    classify_collision,
    compile_sequence,
    validate_sequence,
)
from kinetic_sdk.tool.base import Tool, ToolResult

# --------------------------------------------------------------------------- #
# Cấu hình 5 phân đoạn chuẩn Extreme Demon
# --------------------------------------------------------------------------- #
PHASE = Literal["Intro", "Build-up", "Drop 1", "Break", "Final Drop"]

# Thứ tự & tỉ trọng thời lượng mặc định (% tổng duration).
PLAN_PHASES: list[dict[str, Any]] = [
    {"phase": "Intro", "weight": 0.10, "mode": "cube", "speed": "1x",
     "cps_min": 1, "cps_max": 2, "theme": "dark_blue"},
    {"phase": "Build-up", "weight": 0.15, "mode": "cube", "speed": "2x",
     "cps_min": 2, "cps_max": 3, "theme": "dark_blue"},
    {"phase": "Drop 1", "weight": 0.30, "mode": "ship", "speed": "3x",
     "cps_min": 3, "cps_max": 5, "theme": "blood_red"},
    {"phase": "Break", "weight": 0.10, "mode": "cube", "speed": "2x",
     "cps_min": 1, "cps_max": 2, "theme": "neon_cyan"},
    {"phase": "Final Drop", "weight": 0.35, "mode": "wave", "speed": "4x",
     "cps_min": 4, "cps_max": 6, "theme": "void_purple"},
]

# Tốc độ đơn vị GD theo speed token.
SPEED_FACTOR = {"1x": 1.0, "2x": 2.0, "3x": 3.0, "4x": 4.0}
# CPS nền theo chế độ.
MODE_CPS = {"cube": 1.0, "ship": 0.6, "wave": 1.6}

COLOR_THEMES: dict[str, dict[str, str]] = {
    "dark_blue": {"outline": "80,100,255", "fill": "20,40,90", "hazard": "255,60,60", "deco": "120,160,255"},
    "blood_red": {"outline": "255,40,40", "fill": "120,0,10", "hazard": "255,180,40", "deco": "255,90,90"},
    "neon_cyan": {"outline": "0,255,220", "fill": "0,60,120", "hazard": "255,80,200", "deco": "0,255,240"},
    "void_purple": {"outline": "200,80,255", "fill": "60,10,90", "hazard": "255,30,240", "deco": "150,80,255"},
    "gold_fire": {"outline": "255,200,40", "fill": "120,40,0", "hazard": "255,40,0", "deco": "255,180,80"},
}


class SectionPlan(BaseModel):
    id: str = ""
    phase: PHASE
    mode: Literal["cube", "ship", "wave"]
    speed: Literal["1x", "2x", "3x", "4x"]
    duration_seconds: float
    cps_min: int
    cps_max: int
    color_theme: str = "dark_blue"


class PlannerPlan(BaseModel):
    total_seconds: float
    target_difficulty: str = "extreme"
    bpm: int = 128
    sections: list[SectionPlan] = Field(default_factory=list)


class LayoutSection(BaseModel):
    section_id: str
    prefab_ids: list[str] = Field(default_factory=list)


class SectionLayout(BaseModel):
    sections: list[LayoutSection] = Field(default_factory=list)


class FxItem(BaseModel):
    type: Literal["pulse", "alpha", "camera"]
    target: Literal["outline", "hazard", "deco", "fill"] | None = None
    params: dict[str, Any] = Field(default_factory=dict)


class SectionFx(BaseModel):
    section_id: str
    beat_interval: int = 4
    pulse_palette: str = "dark_blue"
    cam_effects: dict[str, Any] = Field(default_factory=dict)
    fx: list[FxItem] = Field(default_factory=list)


class SectionFxMap(BaseModel):
    sections: list[SectionFx] = Field(default_factory=list)


# --------------------------------------------------------------------------- #
# Pha 1 — plan
# --------------------------------------------------------------------------- #
def plan_level_sections(
    total_seconds: float,
    target_difficulty: str = "extreme",
    bpm: int = 128,
    *,
    slots: int | None = None,
) -> PlannerPlan:
    """Chia tổng thời lượng thành 5 phân đoạn chuẩn Extreme Demon."""
    if total_seconds <= 0:
        raise ValueError("total_seconds phải > 0")
    plan = PlannerPlan(total_seconds=total_seconds, target_difficulty=target_difficulty, bpm=bpm)
    used = 0.0
    remaining_slots = slots if slots is not None else len(PLAN_PHASES)
    for i, cfg in enumerate(PLAN_PHASES):
        if i >= remaining_slots:
            break
        if i == remaining_slots - 1:
            dur = total_seconds - used  # phân đoạn cuối hấp thụ phần dư
        else:
            dur = max(1.0, round(total_seconds * cfg["weight"], 1))
        plan.sections.append(
            SectionPlan(
                id=f"s{i + 1}",
                phase=cfg["phase"],
                mode=cfg["mode"],
                speed=cfg["speed"],
                duration_seconds=max(1.0, dur),
                cps_min=cfg["cps_min"],
                cps_max=cfg["cps_max"],
                color_theme=cfg["theme"],
            )
        )
        used += dur
    return plan


def plan_sections_payload(
    total_seconds: float,
    target_difficulty: str,
    bpm: int,
) -> str:
    return plan_level_sections(total_seconds, target_difficulty, bpm).model_dump_json()


# --------------------------------------------------------------------------- #
# Pha 2 — cps, search, inspect, validate_and_simulate
# --------------------------------------------------------------------------- #
def estimate_cps(prefab: Prefab) -> float:
    """Ước lượng Click-per-Second cho một prefab (heuristic cho search/filter)."""
    base = MODE_CPS.get(prefab.mode, 1.0)
    speed = SPEED_FACTOR.get(prefab.speed, 1.0)
    hazards = sum(1 for o in prefab.objects if classify_collision(o) == "hazard")
    density = 1.0 + (hazards / max(1.0, prefab.width / 60.0))
    return round(base * speed * 0.22 * density, 2)


def search_prefabs_payload(
    library: PrefabLibrary,
    mode: str | None = None,
    speed: str | None = None,
    min_cps: float | None = None,
    max_cps: float | None = None,
    style_tags: str | None = None,
) -> str:
    """Tìm prefab theo mode/speed/dải CPS (có thể dùng từ Tool)."""
    out = []
    lib = library or DEFAULT_LIBRARY
    for prefab in lib.all().values():
        if mode and prefab.mode != mode:
            continue
        if speed and prefab.speed != speed:
            continue
        cps = estimate_cps(prefab)
        if min_cps is not None and cps < min_cps:
            continue
        if max_cps is not None and cps > max_cps:
            continue
        if style_tags:
            tags = [t.strip().lower() for t in style_tags.split(",") if t.strip()]
            if tags and not any(t in str(prefab.id) for t in tags):
                # style_tags mềm: không hard-require
                pass
        out.append({
            "id": prefab.id, "mode": prefab.mode, "speed": prefab.speed,
            "cps": cps, "width": prefab.width,
            "entry_y": prefab.entry_y, "exit_y": prefab.exit_y,
            "corridor": [prefab.safe_corridor.y_min, prefab.safe_corridor.y_max],
            "objects": len(prefab.objects), "triggers": len(prefab.triggers),
        })
    return json.dumps(out, ensure_ascii=False)


def inspect_prefab_payload(library: PrefabLibrary, prefab_id: str) -> str:
    prefab = (library or DEFAULT_LIBRARY).get(prefab_id)
    return prefab.model_dump_json()


def validate_and_simulate(
    sections: SectionLayout | dict | list,
    *,
    library: PrefabLibrary | None = None,
) -> dict[str, Any]:
    """Kiểm tra layout (liên tục Y, corridor clearance, cấm lặp prefab liên tiếp)
    + simulate: ước lượng khó/dễ. Trả dict {ok, issues, per_section, simulated}."""
    lib = library or DEFAULT_LIBRARY
    if isinstance(sections, (dict, list)):
        sections = SectionLayout.model_validate(sections)
    issues: list[dict[str, Any]] = []
    all_prefabs: list[str] = []
    per_section: list[dict[str, Any]] = []

    for sec in sections.sections:
        if not sec.prefab_ids:
            issues.append({"severity": "error", "message": f"Section {sec.section_id} rỗng prefab"})
            continue
        # cấm lặp cùng 1 prefab 2 lần liên tiếp
        for i in range(1, len(sec.prefab_ids)):
            if sec.prefab_ids[i] == sec.prefab_ids[i - 1]:
                issues.append({
                    "severity": "error",
                    "message": f"Section {sec.section_id}: prefab {sec.prefab_ids[i]} lặp liên tiếp",
                })
        validation = validate_sequence(sec.prefab_ids, library=lib)
        for iss in validation.issues:
            issues.append({
                "severity": iss.severity,
                "message": f"[{sec.section_id}] {iss.message}",
            })
        all_prefabs += sec.prefab_ids
        per_section.append({
            "section_id": sec.section_id,
            "prefab_count": len(sec.prefab_ids),
            "estimated_cps": round(
                sum(estimate_cps(lib.get(p)) for p in sec.prefab_ids) / max(1, len(sec.prefab_ids)),
                2,
            ),
        })

    # Overlap corridor giữa các section liền kề
    prev_corridor = None
    prev_exit_y = None
    for sec in sections.sections:
        if not sec.prefab_ids:
            continue
        first = lib.get(sec.prefab_ids[0])
        last = lib.get(sec.prefab_ids[-1])
        if prev_corridor is not None and not first.safe_corridor.overlap(prev_corridor):
            issues.append({
                "severity": "error",
                "message": f"Section {sec.section_id}: corridor không giao với section trước",
            })
        if prev_exit_y is not None:
            delta = abs(prev_exit_y - first.entry_y)
            if delta > 90:
                issues.append({
                    "severity": "error",
                    "message": f"Section {sec.section_id}: lệch Y đầu section = {delta:.1f}",
                })
        prev_corridor = last.safe_corridor
        prev_exit_y = last.exit_y

    ok = all(i["severity"] != "error" for i in issues)
    return {
        "ok": ok,
        "issues": issues,
        "per_section": per_section,
        "simulated": {
            "total_prefabs": len(all_prefabs),
            "avg_cps": round(sum(p["estimated_cps"] for p in per_section) / max(1, len(per_section)), 2),
        },
    }


def repair_sections(
    layout: SectionLayout | dict | list,
    *,
    library: PrefabLibrary | None = None,
    max_rounds: int = 5,
) -> tuple[SectionLayout, dict[str, Any]]:
    """Lưới an toàn tất định: tự sửa layout cho tới khi validate_and_simulate pass.

    Các lỗi tự sửa được:
      * prefab lặp liên tiếp trong cùng section -> bỏ bản trùng.
      * section/prefab không tồn tại -> bỏ.
    Lỗi không tự sửa được (corridor clearance, safe_corridor không giao)
    cần chọn lại prefab — để vòng lặp LLM (LayoutAgent) xử lý; nếu sau
    ``max_rounds`` vẫn lỗi thì trả về ok=False.

    Trả về ``(layout_đã_sửa, summary)`` trong đó summary có ``ok`` và ``issues``.
    """
    lib = library or DEFAULT_LIBRARY
    if isinstance(layout, (dict, list)):
        layout = SectionLayout.model_validate(layout)

    current = layout
    for rounds_used in range(1, max_rounds + 1):
        simulation = validate_and_simulate(current, library=lib)
        if simulation["ok"]:
            return current, {"ok": True, "rounds_used": rounds_used - 1, "issues": simulation["issues"]}

        # sửa: bỏ prefab không tồn tại + bỏ lặp liên tiếp
        fixed: list[LayoutSection] = []
        changed = False
        for sec in current.sections:
            ids: list[str] = []
            for pid in sec.prefab_ids:
                if pid not in lib.all():
                    changed = True
                    continue
                if ids and ids[-1] == pid:
                    changed = True  # lặp liên tiếp
                    continue
                ids.append(pid)
            fixed.append(LayoutSection(section_id=sec.section_id, prefab_ids=ids))
        if not changed:
            return current, {"ok": False, "rounds_used": rounds_used, "issues": simulation["issues"]}
        current = SectionLayout(sections=fixed)

    final = validate_and_simulate(current, library=lib)
    return current, {"ok": final["ok"], "rounds_used": max_rounds, "issues": final["issues"]}


# --------------------------------------------------------------------------- #
# Pha 3 — FX
# --------------------------------------------------------------------------- #
def inject_section_fx(
    section_id: str,
    beat_interval: int = 4,
    pulse_palette: str = "dark_blue",
    cam_effects: dict[str, Any] | None = None,
) -> SectionFx:
    """Rải Pulse (outline/hazard), Alpha (deco), Camera cho một section."""
    cam = cam_effects or {}
    palette = COLOR_THEMES.get(pulse_palette, COLOR_THEMES["dark_blue"])
    fx: list[FxItem] = [
        FxItem(type="pulse", target="outline",
               params={"color": palette["outline"], "opacity": 1.0,
                       "fade_in": 0.2, "fade_out": 0.2}),
        FxItem(type="pulse", target="hazard",
               params={"color": palette["hazard"], "opacity": 1.0,
                       "fade_in": 0.1, "fade_out": 0.15}),
        FxItem(type="alpha", target="deco",
               params={"opacity": 0.35, "duration": max(1.0, beat_interval * 0.5)}),
    ]
    if cam.get("enabled", True):
        fx.append(FxItem(type="camera", target=None,
                         params={"zoom": cam.get("zoom", 1.0),
                                 "relative": cam.get("relative", False)}))
    return SectionFx(
        section_id=section_id,
        beat_interval=beat_interval,
        pulse_palette=pulse_palette,
        cam_effects=cam,
        fx=fx,
    )


def inject_section_fx_payload(section_id, beat_interval, pulse_palette, cam_effects) -> str:
    return inject_section_fx(section_id, beat_interval, pulse_palette, cam_effects).model_dump_json()


# --------------------------------------------------------------------------- #
# Pha 4 — compile tổng hợp
# --------------------------------------------------------------------------- #
def compile_plan(
    plan: PlannerPlan | dict,
    layout: SectionLayout | dict | list,
    fx: SectionFxMap | dict | list,
    *,
    library: PrefabLibrary | None = None,
    start_x: float = 0.0,
) -> CompiledLevel:
    """Ghép plan + layout + fx -> CompiledLevel (objects + triggers + segments)."""
    lib = library or DEFAULT_LIBRARY
    if isinstance(plan, dict):
        plan = PlannerPlan.model_validate(plan)
    if isinstance(layout, (dict, list)):
        layout = SectionLayout.model_validate(layout)
    if isinstance(fx, (dict, list)):
        fx = SectionFxMap.model_validate(fx)

    # map section_id -> prefab_ids (theo thứ tự sections trong plan)
    layout_by_sec = {s.section_id: s.prefab_ids for s in layout.sections}

    flattened: list[str] = []
    section_bounds: dict[str, tuple[int, int]] = {}
    for sec in plan.sections:
        prefabs = layout_by_sec.get(sec.id, [])
        start = len(flattened)
        flattened += prefabs
        section_bounds[sec.id] = (start, len(flattened))

    level = compile_sequence(flattened, library=lib, start_x=start_x)

    # Áp FX: với mỗi section, nhắm group của role trong các segment của section.
    fx_by_sec = {f.section_id: f for f in fx.sections}
    extra_triggers: list[CompiledTrigger] = []
    for f in fx.sections:
        start, end = section_bounds.get(f.section_id, (0, 0))
        segs = level.segments[start:end]
        role_group: dict[str, int | None] = {}
        for seg in segs:
            for role, gid in seg.groups_by_role.items():
                if gid is not None:
                    role_group.setdefault(role, gid)
        for item in f.fx:
            if not item.params:
                continue
            target = role_group.get(item.target) if item.target else None
            extra_triggers.append(CompiledTrigger(
                type=item.type,
                x=0.0,
                y=0.0,
                target_group=target or 0,
                params=item.params,
            ))

    level.triggers.extend(extra_triggers)
    return level


# --------------------------------------------------------------------------- #
# Tool subclasses (đi qua agent loop + subagent + policy)
# --------------------------------------------------------------------------- #
def _result(output: Any) -> ToolResult:
    return ToolResult(output=output if isinstance(output, str) else json.dumps(output, ensure_ascii=False))


class PlanSectionsTool(Tool):
    name = "plan_sections"
    description = "Chia map thành các phân đoạn chuẩn Extreme Demon và chốt tốc độ/CPS/màu."
    parameters = {
        "type": "object",
        "properties": {
            "total_seconds": {"type": "number"},
            "target_difficulty": {"type": "string"},
            "bpm": {"type": "integer"},
        },
        "required": ["total_seconds", "target_difficulty", "bpm"],
    }

    def __init__(self, library: PrefabLibrary | None = None) -> None:
        self._library = library or DEFAULT_LIBRARY
        self.thread_safe = True

    def execute(self, total_seconds: float, target_difficulty: str = "extreme", bpm: int = 128, **_: Any) -> ToolResult:
        return _result(plan_sections_payload(total_seconds, target_difficulty, bpm))


class SearchPrefabsTool(Tool):
    name = "search_prefabs"
    description = "Tìm prefab theo mode, speed, dải CPS và style."
    parameters = {
        "type": "object",
        "properties": {
            "mode": {"type": "string"},
            "speed": {"type": "string"},
            "min_cps": {"type": "number"},
            "max_cps": {"type": "number"},
            "style_tags": {"type": "string"},
        },
    }

    def __init__(self, library: PrefabLibrary | None = None) -> None:
        self._library = library or DEFAULT_LIBRARY
        self.thread_safe = True

    def execute(self, mode: str | None = None, speed: str | None = None,
                min_cps: float | None = None, max_cps: float | None = None,
                style_tags: str | None = None, **_: Any) -> ToolResult:
        return _result(
            search_prefabs_payload(self._library, mode, speed, min_cps, max_cps, style_tags)
        )


class InspectPrefabTool(Tool):
    name = "inspect_prefab"
    description = "Xem chi tiết một prefab (objects, triggers, safe_corridor)."
    parameters = {"type": "object", "properties": {"prefab_id": {"type": "string"}}, "required": ["prefab_id"]}

    def __init__(self, library: PrefabLibrary | None = None) -> None:
        self._library = library or DEFAULT_LIBRARY
        self.thread_safe = True

    def execute(self, prefab_id: str, **_: Any) -> ToolResult:
        try:
            return _result(inspect_prefab_payload(self._library, prefab_id))
        except KeyError as exc:
            return ToolResult(error=json.dumps({"error": str(exc)}, ensure_ascii=False))


class ValidateAndSimulateTool(Tool):
    name = "validate_and_simulate"
    description = "Xác nhận layout (liên tục Y, corridor, cấm lặp prefab) và simulate."
    parameters = {"type": "object", "properties": {"sections_json": {"type": "string"}}, "required": ["sections_json"]}

    def __init__(self, library: PrefabLibrary | None = None) -> None:
        self._library = library or DEFAULT_LIBRARY
        self.thread_safe = True

    def execute(self, sections_json: str, **_: Any) -> ToolResult:
        try:
            data = json.loads(sections_json)
        except json.JSONDecodeError as exc:
            return ToolResult(error=json.dumps({"ok": False, "issues": [{"severity": "error", "message": f"JSON lỗi: {exc}"}]}, ensure_ascii=False))
        return _result(validate_and_simulate(data, library=self._library))


class InjectSectionFxTool(Tool):
    name = "inject_section_fx"
    description = "Rải Pulse/Alpha/Camera cho một section theo nhịp."
    parameters = {
        "type": "object",
        "properties": {
            "section_id": {"type": "string"},
            "beat_interval": {"type": "integer"},
            "pulse_palette": {"type": "string"},
            "cam_effects": {"type": "object"},
        },
        "required": ["section_id"],
    }

    def __init__(self) -> None:
        self.thread_safe = True

    def execute(self, section_id: str, beat_interval: int = 4, pulse_palette: str = "dark_blue",
                cam_effects: dict[str, Any] | None = None, **_: Any) -> ToolResult:
        return _result(
            inject_section_fx_payload(section_id, beat_interval, pulse_palette, cam_effects)
        )


ALL_PHASE_TOOLS = [
    PlanSectionsTool,
    SearchPrefabsTool,
    InspectPrefabTool,
    ValidateAndSimulateTool,
    InjectSectionFxTool,
]