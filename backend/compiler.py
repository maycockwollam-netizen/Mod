"""Lõi logic biên dịch prefab thành level Geometry Dash.

Trách nhiệm:
  * Tải thư viện prefab từ backend/prefabs/*.json (pydantic-validated).
  * Validate chuỗi prefab nối tiếp (tính liên tục Y, overlap safe-corridor,
    độ thông của hành lang — xem ``corridor_clearance_check``).
  * Tự động cấp Group ID duy nhất cho mọi biến ``$G*``.
  * Ánh xạ ``color_role`` -> kênh màu/Z-layer/opacity cố định của GD.
  * Xuất mảng JSON phẳng (objects + triggers) với toạ độ tuyệt đối.
"""

from __future__ import annotations

import json
import re
from pathlib import Path
from typing import Any, Literal

from pydantic import BaseModel, Field, field_validator

BACKEND_DIR = Path(__file__).resolve().parent
PREFABS_DIR = BACKEND_DIR / "prefabs"

# --------------------------------------------------------------------------- #
# Hằng số thiết kế GD (chiến lược "nhìn rõ lối đi")
# --------------------------------------------------------------------------- #
Role = Literal["outline", "fill", "hazard", "deco"]
Mode = Literal["cube", "ship", "wave"]
Speed = Literal["1x", "2x", "3x", "4x"]
TriggerType = Literal["move", "pulse", "alpha", "camera"]

SUPPORTED_MODES: tuple[Mode, ...] = ("cube", "ship", "wave")
SUPPORTED_SPEEDS: tuple[Speed, ...] = ("1x", "2x", "3x", "4x")
SUPPORTED_ROLES: tuple[Role, ...] = ("outline", "fill", "hazard", "deco")

# Kênh màu cố định theo vai trò (ở góc nhìn đẹp mắt + dễ nhận biết).
COLOR_CHANNEL_BY_ROLE: dict[Role, int] = {
    "outline": 101,  # viền — kênh riêng để Pulse đổi màu đồng bộ
    "fill": 102,     # thân khối
    "hazard": 103,   # vật cản chết người — luôn kênh riêng, tương phản cao
    "deco": 104,     # trang trí mờ phía sau
}

# Z-layer GD: 0=B1, 1=B2, 2=B3, 3=B4, 10=default, 4=T1, 5=T2, 6=T3, 7=T4
# outline/hazard nổi trên cùng (T1), fill ở default, deco chìm dưới (B1).
Z_LAYER_BY_ROLE: dict[Role, int] = {
    "outline": 4,
    "fill": 10,
    "hazard": 4,
    "deco": 0,
}

# Opacity (0..1). Deco giảm độ mờ để "che mắt nhưng vẫn thấy rõ lối đi".
OPACITY_BY_ROLE: dict[Role, float] = {
    "outline": 1.0,
    "fill": 0.9,
    "hazard": 1.0,
    "deco": 0.35,
}

# Ngưỡng liên tục Y giữa 2 prefab kề nhau (đơn vị GD).
Y_CONTINUITY_WARN = 40.0
Y_CONTINUITY_ERROR = 90.0

# Bảng hitbox (w, h) theo object id GD — dùng cho bot raycast + kiểm thử
# độ thông hành lang. Có thể tinh chỉnh khi đo thực tế trong editor.
HITBOX_SIZES: dict[int, tuple[float, float]] = {
    1: (30.0, 12.0),   # spike
    2: (60.0, 24.0),   # spike lớn
    3: (30.0, 12.0),   # spike
    8: (30.0, 30.0),   # khối solid
}
DEFAULT_HITBOX: tuple[float, float] = (30.0, 30.0)

# Object id cấu thành portal đổi chế độ (ship=13, wave=16, ...).
PORTAL_OBJECT_IDS: frozenset[int] = frozenset({13, 16})

GROUP_VAR_PATTERN = re.compile(r"^\$G(\d+)$")


# --------------------------------------------------------------------------- #
# Models
# --------------------------------------------------------------------------- #
class SafeCorridor(BaseModel):
    """Dải Y an toàn: vật cản chết người được phép vi phạm cả dải (vẫn phải
    chừa lối đi — kiểm tra bằng ``corridor_clearance_check``)."""

    y_min: float
    y_max: float

    def overlap(self, other: "SafeCorridor") -> bool:
        return self.y_min <= other.y_max and other.y_min <= self.y_max


class PrefabObject(BaseModel):
    id: int = Field(gt=0)
    dx: float = 0.0
    dy: float = 0.0
    rot: float = 0.0
    z_layer: int | None = None  # override thủ công; None -> theo color_role
    color_role: Role
    group_var: str | None = None
    collision: Literal["hazard", "solid", "portal", "none"] | None = None

    @field_validator("group_var")
    @classmethod
    def _check_group_var(cls, v: str | None) -> str | None:
        if v is not None and not GROUP_VAR_PATTERN.match(v):
            raise ValueError(f"group_var phải dạng '$G<so>', nhận: {v!r}")
        return v


class Trigger(BaseModel):
    type: TriggerType
    dx: float = 0.0
    dy: float = 0.0
    target_group_var: str | None = None  # None -> không nhóm (vd trigger Camera)
    params: dict[str, Any] = Field(default_factory=dict)

    @field_validator("target_group_var")
    @classmethod
    def _check_target(cls, v: str | None) -> str | None:
        if v is None:
            return None
        if not GROUP_VAR_PATTERN.match(v):
            raise ValueError(f"target_group_var phải dạng '$G<so>', nhận: {v!r}")
        return v


class Prefab(BaseModel):
    id: str
    mode: Mode
    speed: Speed
    width: float = Field(gt=0)
    entry_y: float
    exit_y: float
    safe_corridor: SafeCorridor
    objects: list[PrefabObject] = Field(min_length=1)
    triggers: list[Trigger] = Field(default_factory=list)


class SequenceIssue(BaseModel):
    severity: Literal["error", "warning"]
    message: str
    prefab_index: int | None = None
    suggestion: str | None = None


class SequenceValidation(BaseModel):
    ok: bool
    issues: list[SequenceIssue] = Field(default_factory=list)


class CompiledObject(BaseModel):
    id: int
    x: float
    y: float
    rot: float
    z_layer: int
    z_order: int
    color_role: Role
    color_channel: int
    opacity: float
    group: int | None
    collision: Literal["hazard", "solid", "portal", "none"]


class CompiledTrigger(BaseModel):
    type: TriggerType
    x: float
    y: float
    target_group: int
    params: dict[str, Any] = Field(default_factory=dict)


class CompiledSegment(BaseModel):
    index: int
    prefab_id: str
    mode: Mode
    speed: Speed
    x_start: float
    x_end: float
    entry_y_abs: float
    exit_y_abs: float
    safe_corridor: SafeCorridor
    # Group ID đã resolve theo vai trò (fill/hazard/outline/deco...) để FX
    # trigger có thể nhắm đúng nhóm của riêng phân đoạn này.
    groups_by_role: dict[str, int | None] = Field(default_factory=dict)


class CompiledLevel(BaseModel):
    sequence: list[str]
    objects: list[CompiledObject] = Field(default_factory=list)
    triggers: list[CompiledTrigger] = Field(default_factory=list)
    segments: list[CompiledSegment] = Field(default_factory=list)
    issues: list[SequenceIssue] = Field(default_factory=list)

    def to_json(self) -> str:
        return json.dumps(
            {"objects": [o.model_dump() for o in self.objects],
             "triggers": [t.model_dump() for t in self.triggers]},
            ensure_ascii=False,
        )


# --------------------------------------------------------------------------- #
# Thư viện prefab
# --------------------------------------------------------------------------- #
class PrefabLibrary:
    def __init__(self, dirpath: Path | str = PREFABS_DIR) -> None:
        self.dirpath = Path(dirpath)
        self._cache: dict[str, Prefab] | None = None

    def _load_all(self) -> dict[str, Prefab]:
        if self._cache is not None:
            return self._cache
        prefabs: dict[str, Prefab] = {}
        if not self.dirpath.is_dir():
            raise FileNotFoundError(f"Thư mục prefabs không tồn tại: {self.dirpath}")
        for path in sorted(self.dirpath.glob("*.json")):
            data = json.loads(path.read_text(encoding="utf-8"))
            if isinstance(data, list):
                entries = data
            else:
                entries = [data]
            for entry in entries:
                prefab = Prefab.model_validate(entry)
                prefabs[prefab.id] = prefab
        self._cache = prefabs
        return prefabs

    def get(self, prefab_id: str) -> Prefab:
        try:
            return self._load_all()[prefab_id]
        except KeyError:
            raise KeyError(
                f"Prefab không tồn tại: {prefab_id!r}. "
                f"Có sẵn: {sorted(self._load_all())}"
            ) from None

    def all(self) -> dict[str, Prefab]:
        return dict(self._load_all())

    def search(
        self,
        mode: Mode | None = None,
        speed: Speed | None = None,
        difficulty: str | None = None,
    ) -> list[Prefab]:
        """Tìm prefab theo mode/speed/difficulty (difficulty khớp tên file)."""
        results = []
        for prefab in self._load_all().values():
            if mode is not None and prefab.mode != mode:
                continue
            if speed is not None and prefab.speed != speed:
                continue
            results.append(prefab)
        if difficulty:
            results = [
                p for p in results if difficulty.lower() in str(p.id).lower()
            ]
        return sorted(results, key=lambda p: p.id)


DEFAULT_LIBRARY = PrefabLibrary()


class DictLibrary(PrefabLibrary):
    """Thư viện prefab trong bộ nhớ — dùng cho transition sinh động."""

    def __init__(self, prefabs: dict[str, Prefab]) -> None:
        self.dirpath = Path(".")
        self._cache = dict(prefabs)


def classify_collision(obj: PrefabObject) -> Literal["hazard", "solid", "portal", "none"]:
    """Xác định loại va chạm: ưu tiên khai báo tường minh, fallback theo role."""
    if obj.collision is not None:
        return obj.collision
    if obj.id in PORTAL_OBJECT_IDS:
        return "portal"
    if obj.color_role == "hazard":
        return "hazard"
    if obj.color_role == "deco":
        return "none"
    return "solid"


def hitbox_size(obj: PrefabObject) -> tuple[float, float]:
    return HITBOX_SIZES.get(obj.id, DEFAULT_HITBOX)


# --------------------------------------------------------------------------- #
# Kiểm tra độ thông hành lang (chống "tường chết người")
# --------------------------------------------------------------------------- #
def corridor_clearance_check(
    prefab: Prefab,
    *,
    step: float = 15.0,
) -> tuple[bool, list[SequenceIssue]]:
    """Đảm bảo trong safe_corridor không có cột x nào bị hazard bịt kín
    toàn bộ chiều cao (luôn còn lối đi). Dùng grid X với bước ``step``."""

    issues: list[SequenceIssue] = []
    if prefab.safe_corridor.y_max <= prefab.safe_corridor.y_min:
        return False, [SequenceIssue(
            severity="error",
            message=f"safe_corridor của {prefab.id} không hợp lệ (y_min >= y_max).",
        )]

    x = -step / 2
    width_ok = True
    while x <= prefab.width + step:
        intervals: list[tuple[float, float]] = []
        for obj in prefab.objects:
            if classify_collision(obj) != "hazard":
                continue
            half_w = hitbox_size(obj)[0] / 2.0
            ox_min, ox_max = obj.dx - half_w, obj.dx + half_w
            if ox_max < x or ox_min > x + step:
                continue
            half_h = hitbox_size(obj)[1] / 2.0
            oy, oy2 = obj.dy - half_h, obj.dy + half_h
            lo = max(oy, prefab.safe_corridor.y_min)
            hi = min(oy2, prefab.safe_corridor.y_max)
            if hi > lo:
                intervals.append((lo, hi))
        intervals.sort()
        covered = 0.0
        for lo, hi in intervals:
            if lo > covered:
                break  # còn khe hở
            covered = max(covered, hi)
        if covered < prefab.safe_corridor.y_max - prefab.safe_corridor.y_min - 1e-6:
            pass  # có lối đi ở cột này
        else:
            width_ok = False
            issues.append(SequenceIssue(
                severity="error",
                message=(
                    f"Prefab {prefab.id}: hazard bịt kín safe_corridor tại "
                    f"cột x≈{x:.0f} — đổi lại vị trí/loại vật cản."
                ),
            ))
        x += step
    return width_ok, issues


# --------------------------------------------------------------------------- #
# Validate chuỗi
# --------------------------------------------------------------------------- #
def _validate_prefabs(prefabs: list[Prefab]) -> SequenceValidation:
    """Kiểm tra danh sách Prefab đã resolve: liên tục Y, overlap corridor,
    độ thông hành lang của từng prefab."""
    issues: list[SequenceIssue] = []
    if not prefabs:
        return SequenceValidation(ok=False, issues=[
            SequenceIssue(severity="error", message="Chuỗi prefab rỗng."),
        ])

    for i in range(len(prefabs) - 1):
        prev, nxt = prefabs[i], prefabs[i + 1]
        delta = abs(prev.exit_y - nxt.entry_y)
        if delta > Y_CONTINUITY_ERROR:
            issues.append(SequenceIssue(
                severity="error",
                prefab_index=i + 1,
                message=(
                    f"${prev.id} → ${nxt.id}: lệch Y={delta:.1f} quá ngưỡng "
                    f"cho phép ({Y_CONTINUITY_ERROR:.0f})."
                ),
                suggestion="Chèn cụm chuyển tiếp hoặc chọn prefab entry_y gần hơn.",
            ))
        elif delta > Y_CONTINUITY_WARN:
            issues.append(SequenceIssue(
                severity="warning",
                prefab_index=i + 1,
                message=(
                    f"${prev.id} → ${nxt.id}: lệch Y={delta:.1f} cần chú ý "
                    f"(ngưỡng cảnh báo {Y_CONTINUITY_WARN:.0f})."
                ),
            ))

        if not prev.safe_corridor.overlap(nxt.safe_corridor):
            issues.append(SequenceIssue(
                severity="error",
                prefab_index=i + 1,
                message=(
                    f"Safe-corridor của {prev.id} [{prev.safe_corridor.y_min},"
                    f"{prev.safe_corridor.y_max}] và {nxt.id} "
                    f"[{nxt.safe_corridor.y_min},{nxt.safe_corridor.y_max}] "
                    f"không giao nhau — người chơi không thể chuyển tiếp."
                ),
            ))

    # Kiểm tra độ thông hành lang của từng prefab.
    for i, prefab in enumerate(prefabs):
        _, corr_issues = corridor_clearance_check(prefab)
        for issue in corr_issues:
            issue.prefab_index = i
            issues.append(issue)

    ok = all(issue.severity != "error" for issue in issues)
    return SequenceValidation(ok=ok, issues=issues)


def validate_sequence(
    prefab_ids: list[str],
    *,
    library: PrefabLibrary | None = None,
) -> SequenceValidation:
    """Kiểm tra chuỗi prefab theo id: tồn tại, liên tục Y, overlap corridor."""
    lib = library or DEFAULT_LIBRARY
    if not prefab_ids:
        return SequenceValidation(ok=False, issues=[
            SequenceIssue(severity="error", message="Chuỗi prefab rỗng."),
        ])

    prefabs: list[Prefab] = []
    for i, pid in enumerate(prefab_ids):
        try:
            prefabs.append(lib.get(pid))
        except KeyError:
            return SequenceValidation(ok=False, issues=[
                SequenceIssue(
                    severity="error",
                    prefab_index=i,
                    message=f"Prefab không tồn tại: {pid}",
                ),
            ])
    return _validate_prefabs(prefabs)


# --------------------------------------------------------------------------- #
# Compile chuỗi
# --------------------------------------------------------------------------- #
class CompileError(ValueError):
    """Chuỗi prefab không hợp lệ và không thể tự sửa bằng cụm chuyển tiếp."""


def build_transition_prefab(prev: Prefab, nxt: Prefab) -> Prefab:
    """Tạo prefab "cầu thang" nối từ exit_y(prev) về entry_y(nxt).

    Là một dốc gồm các khối solid (id 8, color_role fill) chạy từ
    (0, prev.exit_y) đến (width, nxt.entry_y) — thay đổi cao độ dần để
    người chơi không bị rơi tự do qua chênh Y nhỏ.
    """

    delta = nxt.entry_y - prev.exit_y
    width = 180.0
    steps = max(1, int(abs(delta) // 30) + 1)
    objects: list[PrefabObject] = []
    step_w = width / steps
    # Sàn dốc: 1 khối 30 đơn vị cho mỗi bậc, chồng theo hướng delta.
    if abs(delta) > 1e-6:
        for s in range(steps):
            x0 = s * step_w
            y_floor = prev.exit_y + delta * ((s + 1) / max(steps, 1))
            # 2 khối ngang mỗi bậc cho đủ độ dài
            for k in range(max(1, int(step_w // 30))):
                objects.append(PrefabObject(
                    id=8, dx=x0 + k * 30.0 + 15.0, dy=y_floor - 15.0,
                    color_role="fill", group_var="$G1",
                ))
    # Đê chặn dưới (tránh rơi xuống hố) dọc theo cả quãng.
    objects.append(PrefabObject(
        id=8, dx=width / 2 + 15.0, dy=min(prev.exit_y, nxt.entry_y) - 30.0,
        color_role="fill", group_var="$G1",
    ))
    lo_y = min(prev.exit_y, nxt.entry_y)
    hi_y = max(prev.exit_y, nxt.entry_y)
    return Prefab(
        id="transition_<auto>",
        mode=prev.mode,
        speed=prev.speed,
        width=width,
        entry_y=prev.exit_y,
        exit_y=nxt.entry_y,
        safe_corridor=SafeCorridor(y_min=lo_y - 10, y_max=hi_y + 90),
        objects=objects,
    )


def compile_sequence(
    prefab_ids: list[str],
    *,
    library: PrefabLibrary | None = None,
    auto_transition: bool = True,
    start_x: float = 0.0,
) -> CompiledLevel:
    """Biên dịch chuỗi prefab -> level phẳng.

    Nếu một cặp kề lệch Y quá ngưỡng lỗi và ``auto_transition=True``, tự
    chèn ``build_transition_prefab`` vào giữa. Lỗi không tự sửa được (corridor
    không giao nhau / hazard bịt kín lane) vẫn raise ``CompileError``.
    """

    lib = library or DEFAULT_LIBRARY

    # 1) Chèn marker transition giữa các cặp REAL prefab lệch Y quá ngưỡng.
    resolved_ids: list[str] = list(prefab_ids)
    if auto_transition and len(resolved_ids) > 1:
        expanded: list[str] = [resolved_ids[0]]
        for nxt_id in resolved_ids[1:]:
            prev = lib.get(expanded[-1])
            nxt = lib.get(nxt_id)
            if abs(prev.exit_y - nxt.entry_y) > Y_CONTINUITY_ERROR:
                expanded.append("__transition__")
            expanded.append(nxt_id)
        resolved_ids = expanded

    # 2) Đi qua chuỗi đã resolve, dựng transition từ 2 prefab thật hai bên.
    objects: list[CompiledObject] = []
    triggers: list[CompiledTrigger] = []
    segments: list[CompiledSegment] = []
    issues: list[SequenceIssue] = []

    next_group_id = 1
    cursor_x = start_x

    def real_neighbor(pid: str) -> bool:
        return pid != "__transition__"

    placed_prefabs: list[Prefab] = []

    for i, pid in enumerate(resolved_ids):
        is_transition = pid == "__transition__"
        if is_transition:
            prev_pid = next(
                (p for p in reversed(resolved_ids[:i]) if real_neighbor(p)), None
            )
            nxt_pid = next(
                (p for p in resolved_ids[i + 1:] if real_neighbor(p)), None
            )
            if prev_pid is None or nxt_pid is None:
                raise CompileError("Không dựng được transition: thiếu prefab hai bên.")
            prefab = build_transition_prefab(lib.get(prev_pid), lib.get(nxt_pid))
        else:
            prefab = lib.get(pid)
        placed_prefabs.append(prefab)

        # anchor Y: prefab đầu entry tuyệt đối = 0; các prefab sau nối khớp
        # với exit tuyệt đối của prefab trước.
        if i == 0:
            anchor_y = -prefab.entry_y
        else:
            anchor_y = segments[-1].exit_y_abs - prefab.entry_y

        entry_abs = anchor_y + prefab.entry_y
        exit_abs = anchor_y + prefab.exit_y

        # Cấp Group ID duy nhất cho mọi "$G*" CỦA RIÊNG instance này (group_map
        # local theo segment) — 2 bản của cùng prefab không bao giờ dùng chung
        # group, nên trigger của bản này không bắn trúng object của bản kia.
        instance_groups: dict[str, int] = {}
        for obj in prefab.objects:
            if obj.group_var and obj.group_var not in instance_groups:
                instance_groups[obj.group_var] = next_group_id
                next_group_id += 1
        for trig in prefab.triggers:
            if trig.target_group_var and trig.target_group_var not in instance_groups:
                instance_groups[trig.target_group_var] = next_group_id
                next_group_id += 1

        corridor = SafeCorridor(
            y_min=prefab.safe_corridor.y_min + anchor_y,
            y_max=prefab.safe_corridor.y_max + anchor_y,
        )

        z_order = 0
        groups_by_role: dict[str, int | None] = {}
        for obj in prefab.objects:
            z_layer = (
                obj.z_layer
                if obj.z_layer is not None
                else Z_LAYER_BY_ROLE[obj.color_role]
            )
            objects.append(CompiledObject(
                id=obj.id,
                x=cursor_x + obj.dx,
                y=anchor_y + obj.dy,
                rot=obj.rot,
                z_layer=z_layer,
                z_order=z_order,
                color_role=obj.color_role,
                color_channel=COLOR_CHANNEL_BY_ROLE[obj.color_role],
                opacity=OPACITY_BY_ROLE[obj.color_role],
                group=instance_groups.get(obj.group_var),
                collision=classify_collision(obj),
            ))
            groups_by_role[obj.color_role] = instance_groups.get(obj.group_var)
            z_order += 1

        for trig in prefab.triggers:
            triggers.append(CompiledTrigger(
                type=trig.type,
                x=cursor_x + trig.dx,
                y=anchor_y + trig.dy,
                target_group=(
                    instance_groups[trig.target_group_var]
                    if trig.target_group_var else 0
                ),
                params=trig.params,
            ))

        segments.append(CompiledSegment(
            index=i,
            prefab_id=prefab.id if not is_transition else f"transition@{i}",
            mode=prefab.mode,
            speed=prefab.speed,
            x_start=cursor_x,
            x_end=cursor_x + prefab.width,
            entry_y_abs=entry_abs,
            exit_y_abs=exit_abs,
            safe_corridor=corridor,
            groups_by_role=groups_by_role,
        ))
        cursor_x += prefab.width

    # 3) Re-validate danh sách prefab đã đặt (gồm transition tự sinh); lỗi Y
    #    đã được transition xử lý nên chỉ giữ lỗi corridor/clearance.
    revalidate = _validate_prefabs(placed_prefabs)
    issues.extend(revalidate.issues)
    persistent = [
        iss for iss in revalidate.issues
        if iss.severity == "error" and "lệch Y" not in iss.message
    ]
    if persistent:
        raise CompileError(
            "Không biên dịch được chuỗi: " + "; ".join(i.message for i in persistent)
        )

    return CompiledLevel(
        sequence=resolved_ids,
        objects=objects,
        triggers=triggers,
        segments=segments,
        issues=issues,
    )


def compile_single(prefab_id: str, *, library: PrefabLibrary | None = None) -> CompiledLevel:
    return compile_sequence([prefab_id], library=library, auto_transition=False)


def list_prefabs(library: PrefabLibrary | None = None) -> list[str]:
    return sorted((library or DEFAULT_LIBRARY).all().keys())