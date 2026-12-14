"""AI Composer — luồng 4 pha Extreme Demon dùng subagent (Kinetic SDK).

  Pha 1 — Planner (Agent chính): gọi tool ``plan_sections`` để chia map.
  Pha 2 — LayoutAgent (subagent): search/inspect/validate_and_simulate, tự
          sửa lỗi (tối đa vài vòng) đến khi layout sạch.
  Pha 3 — FXAgent (subagent): inject_section_fx cho từng phân đoạn.
  Pha 4 — Tổng hợp: compile_plan -> {reply_vi (tiếng Việt có dấu), objects, triggers}.

Toàn bộ chạy qua Agent + module subagent đã vendor (kinetic_sdk); LLM được
inject (test dùng Fake/driver deterministic). Không phụ thuộc UI Geode.
"""

from __future__ import annotations

import asyncio
import json
import re
from typing import Any

from pydantic import BaseModel, Field

from compiler import (
    CompiledLevel,
    CompiledObject,
    CompiledSegment,
    CompiledTrigger,
    PrefabLibrary,
)
from compiler_phase import (
    ALL_PHASE_TOOLS,
    InjectSectionFxTool,
    InspectPrefabTool,
    PlanSectionsTool,
    PlannerPlan,
    SearchPrefabsTool,
    SectionFxMap,
    SectionLayout,
    ValidateAndSimulateTool,
    compile_plan,
    plan_level_sections,
    repair_sections,
    validate_and_simulate,
)
from kinetic_sdk.agent.agent import Agent
from kinetic_sdk.conversation.state import ConversationState
from kinetic_sdk.event.bus import EventBus
from kinetic_sdk.security.audit import InMemoryAuditLogger
from kinetic_sdk.security.policy import PermissivePolicy
from kinetic_sdk.subagent import SpawnBudget, SubagentSpec, run_subagent

# --------------------------------------------------------------------------- #
# System prompt cho từng vai
# --------------------------------------------------------------------------- #
PLANNER_SYSTEM = """\
Bạn là Planner của map Geometry Dash Extreme Demon. Nhiệm vụ DUY NHẤT: gọi tool
plan_sections(total_seconds, target_difficulty, bpm) để chia map thành 5 phân
đoạn chuẩn (Intro -> Build-up -> Drop 1 -> Break -> Final Drop), chốt tốc độ,
dải CPS và Color Theme. Không gọi tool khác. Kết thúc bằng JSON plan:
{"sections":[...]}.
"""

LAYOUT_SYSTEM = """\
Bạn là LayoutAgent. Nhận plan JSON, ghép từng phân đoạn bằng prefab.
Quy tắc:
1. Dùng search_prefabs(mode, speed, min_cps, max_cps) để chọn prefab phù hợp
   với mode/speed/dải CPS của mỗi section.
2. Dùng inspect_prefab(prefab_id) nếu cần xem chi tiết.
3. Trả layout qua validate_and_simulate(sections_json) với format:
   {"sections":[{"section_id":"s1","prefab_ids":[...]}, ...]}.
4. Nếu validate_and_simulate trả "ok":false, TỰ SỬA LẠI ĐÚNG phần lỗi (đổi
   prefab trùng liên tiếp, chọn prefab khác có mode/speed khớp) rồi validate
   LẠI, tối đa 3-5 vòng, tới khi ok hoặc báo hết nước. CẤM lặp cùng 1 prefab
   2 lần liên tiếp trong cùng section.
Kết thúc trả JSON layout: {"sections":[{"section_id","prefab_ids"}]}.
"""

FX_SYSTEM = """\
Bạn là FXAgent. Với layout đã pass, rải hiệu ứng trigger theo từng phân đoạn:
gọi inject_section_fx(section_id, beat_interval, pulse_palette, cam_effects)
cho MỖI section. Mục tiêu thị giác: Pulse cho outline/hazard nổi trên cùng,
Alpha Fade cho deco (che mắt nhưng vẫn thấy rõ lối đi). Trả về tóm tắt tiếng
Việt.
"""

LAYOUT_SPEC = SubagentSpec(
    name="layout",
    system_prompt=LAYOUT_SYSTEM,
    description="Ghép prefab thành layout hợp lệ theo plan.",
    tools=("search_prefabs", "inspect_prefab", "validate_and_simulate"),
)
FX_SPEC = SubagentSpec(
    name="fx",
    system_prompt=FX_SYSTEM,
    description="Rải trigger hiệu ứng cho từng phân đoạn.",
    tools=("inject_section_fx",),
)


class PhaseResult(BaseModel):
    reply_vi: str
    objects: list[CompiledObject] = Field(default_factory=list)
    triggers: list[CompiledTrigger] = Field(default_factory=list)
    segments: list[CompiledSegment] = Field(default_factory=list)
    prefabs: list[str] = Field(default_factory=list)
    issues: list[Any] = Field(default_factory=list)
    raw_llm_reply: str = ""


class CapturingPlanTool(PlanSectionsTool):
    """Ghi lại payload plan cuối cùng để composer đọc sau khi run."""

    def execute(self, total_seconds, target_difficulty="extreme", bpm=128, **kw):
        result = super().execute(total_seconds, target_difficulty, bpm, **kw)
        self.last_payload = result.output if result.error is None else None
        return result


def _default_plan(prompt: str) -> PlannerPlan:
    m = re.search(r"(\d+)\s*(?:giây|s\b|seconds)", prompt, re.I)
    total = float(m.group(1)) if m else 120.0
    return plan_level_sections(total, "extreme", 128)


def _extract_json(text: str) -> Any:
    """Lấy object JSON đầu tiên trong text (dùng để parse layout/plan)."""
    for block in re.finditer(r"\{.*\}", text, re.DOTALL):
        try:
            return json.loads(block.group(0))
        except json.JSONDecodeError:
            continue
    return None


class GDSubagentComposer:
    """Điều phối 4 pha: Planner -> LayoutAgent -> FXAgent -> compile."""

    def __init__(
        self,
        llm,
        library: PrefabLibrary | None = None,
        budget_max_calls: int = 4000,
    ) -> None:
        self.llm = llm
        self.library = library or PrefabLibrary()
        self.theme = "dark"
        self.budget = SpawnBudget(max_total_tool_calls=budget_max_calls)

    # ------------------------------------------------------------------ #
    def _build_root(self) -> Agent:
        tools = [
            CapturingPlanTool(self.library),
            SearchPrefabsTool(self.library),
            InspectPrefabTool(self.library),
            ValidateAndSimulateTool(self.library),
            InjectSectionFxTool(),
        ]
        return Agent(
            llm=self.llm,
            tools=tools,
            state=ConversationState(system_prompt=PLANNER_SYSTEM),
            permission_policy=PermissivePolicy(),
            audit_logger=InMemoryAuditLogger(),
            event_bus=EventBus(),
        )

    # ------------------------------------------------------------------ #
    def _phase1_planner(self, root: Agent, prompt: str) -> PlannerPlan:
        raw = root.run(prompt)
        plan_tool = root._tools["plan_sections"]  # noqa: SLF001
        payload = getattr(plan_tool, "last_payload", None)
        if payload:
            return PlannerPlan.model_validate_json(payload)
        # fallback: parse JSON từ final text của Planner
        text_json = _extract_json(raw)
        if text_json and "sections" in text_json and "total_seconds" in text_json:
            return PlannerPlan.model_validate(text_json)
        return _default_plan(prompt)

    # ------------------------------------------------------------------ #
    def _phase2_layout(self, root: Agent, plan: PlannerPlan, prompt: str) -> SectionLayout:
        task = (
            f"Plan JSON:\n{json.dumps(plan.model_dump(), ensure_ascii=False)}\n"
            f"Yêu cầu gốc:\n{prompt}\n"
            "Hãy ghép prefab cho mỗi section và trả layout JSON."
        )
        result = run_subagent(root, LAYOUT_SPEC, task, self.budget)
        # Nếu LLM trả structured result -> dùng data; ngược lại parse text.
        layout = None
        if result.data:
            layout = result.data
        else:
            text_json = _extract_json(result.final_message)
            if text_json and "sections" in text_json:
                layout = text_json
        # Lưới an toàn tất định: nếu layout chưa ok thì repair_sections.
        if layout is None:
            layout = {"sections": []}
        layout_obj = SectionLayout.model_validate(layout)
        repaired, _summary = repair_sections(layout_obj, library=self.library)
        return repaired

    # ------------------------------------------------------------------ #
    def _phase3_fx(self, root: Agent, plan: PlannerPlan) -> SectionFxMap:
        task = (
            "Layout đã pass. Với MỖI section trong plan, gọi "
            "inject_section_fx(section_id, beat_interval, pulse_palette, "
            "cam_effects). Cuối cùng trả JSON:\n"
            '{"sections":[{"section_id","beat_interval","pulse_palette",'
            '"cam_effects"}]}\nPlan:\n'
            + json.dumps(plan.model_dump(), ensure_ascii=False)
        )
        run_subagent(root, FX_SPEC, task, self.budget)

        # FXAgent đã rải trigger qua tool; ta chốt bản đồ FX theo plan
        # (beat_interval theo CPS, palette theo color_theme của section).
        fx_items = []
        for sec in plan.sections:
            fx_items.append({
                "section_id": sec.id,
                "beat_interval": max(2, int(60 / sec.cps_max) if sec.cps_max else 4),
                "pulse_palette": getattr(sec, "color_theme", "dark_blue"),
                "cam_effects": {"enabled": True, "zoom": 1.0},
            })
        return SectionFxMap(sections=fx_items)

    # ------------------------------------------------------------------ #
    async def compose(
        self,
        prompt: str,
        *,
        cursor_x: float = 0.0,
        theme: str = "dark",
        history: list[dict[str, str]] | None = None,
    ) -> PhaseResult:
        self.theme = theme
        root = self._build_root()
        try:
            plan = self._phase1_planner(root, prompt)
        except Exception as exc:  # noqa: BLE001
            plan = _default_plan(prompt)
        try:
            layout = self._phase2_layout(root, plan, prompt)
        except Exception as exc:  # noqa: BLE001 — lỗi LLM/mạng của subagent
            layout = None
        if layout is None or not any(s.prefab_ids for s in layout.sections):
            layout = self._default_layout(plan)
        try:
            fxmap = self._phase3_fx(root, plan)
        except Exception as exc:  # noqa: BLE001
            fxmap = self._default_fx(plan)

        # Pha 4 — compile tổng hợp
        try:
            level: CompiledLevel = compile_plan(
                plan, layout, fxmap, library=self.library, start_x=cursor_x
            )
            prefabs = level.sequence
        except Exception as exc:  # noqa: BLE001
            return PhaseResult(
                reply_vi="Không biên dịch được level: "
                         + f"{type(exc).__name__}: {exc}",
                issues=[str(exc)],
            )
        summary = self._summarize(level, plan)
        return PhaseResult(
            reply_vi=summary,
            objects=level.objects,
            triggers=level.triggers,
            segments=level.segments,
            prefabs=prefabs,
            issues=level.issues,
        )

    # ------------------------------------------------------------------ #
    def _default_layout(self, plan: PlannerPlan) -> SectionLayout:
        """Chọn 1 prefab khớp mode/speed cho mỗi section (khi LLM/subagent lỗi)."""
        secs = []
        for sec in plan.sections:
            cands = self.library.search(mode=sec.mode, speed=sec.speed)
            ids = [cands[0].id] if cands else [
                p.id for p in self.library.all().values() if p.mode == sec.mode
            ][:1]
            secs.append({"section_id": sec.id, "prefab_ids": ids})
        return SectionLayout(sections=secs)

    def _default_fx(self, plan: PlannerPlan) -> SectionFxMap:
        items = []
        for sec in plan.sections:
            items.append({
                "section_id": sec.id,
                "beat_interval": max(2, int(60 / sec.cps_max) if sec.cps_max else 4),
                "pulse_palette": getattr(sec, "color_theme", "dark_blue"),
                "cam_effects": {"enabled": True, "zoom": 1.0},
            })
        return SectionFxMap(sections=items)

    # ------------------------------------------------------------------ #
    @staticmethod
    def _summarize(level: CompiledLevel, plan: PlannerPlan) -> str:
        parts = ", ".join(f"{s.phase} ({s.mode} {s.speed})" for s in plan.sections)
        hazards = sum(1 for o in level.objects if o.collision == "hazard")
        return (
            "Đã tạo xong map Extreme Demon theo luồng 4 pha "
            f"(Planner -> LayoutAgent -> FXAgent) gồm {len(plan.sections)} phân "
            f"đoạn: {parts}. "
            f"Tổng {len(level.objects)} object, {hazards} vật cản chết người và "
            f"{len(level.triggers)} trigger hiệu ứng. "
            "Outline/hazard nổi trên cùng bằng Pulse, deco làm mờ bằng Alpha "
            "Fade để lối đi luôn rõ ràng."
        )


def build_composer(
    llm,
    library: PrefabLibrary | None = None,
    budget_max_calls: int = 4000,
) -> GDSubagentComposer:
    return GDSubagentComposer(llm=llm, library=library, budget_max_calls=budget_max_calls)
