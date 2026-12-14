"""Test lõi compiler: validate_sequence, Auto-Group ID, màu/z-layer, output."""

from __future__ import annotations

import pytest

from compiler import (
    COLOR_CHANNEL_BY_ROLE,
    DEFAULT_LIBRARY,
    DictLibrary,
    OPACITY_BY_ROLE,
    Prefab,
    PrefabObject,
    SafeCorridor,
    Trigger,
    Z_LAYER_BY_ROLE,
    CompileError,
    compile_sequence,
    validate_sequence,
    list_prefabs,
)


# --------------------------------------------------------------------------- #
# validate_sequence
# --------------------------------------------------------------------------- #
def test_validate_all_real_prefabs_pass():
    ids = list_prefabs()
    assert len(ids) >= 8
    for pid in ids:
        result = validate_sequence([pid])
        assert result.ok, f"{pid}: {result.issues}"


def test_validate_empty_sequence_fails():
    result = validate_sequence([])
    assert not result.ok
    assert result.issues[0].severity == "error"


def test_validate_unknown_prefab_fails():
    result = validate_sequence(["khong-ton-tai"])
    assert not result.ok
    assert "không tồn tại" in result.issues[0].message


def _make_prefab(
    pid: str,
    entry_y: float,
    exit_y: float,
    corridor: tuple[float, float],
    *,
    mode: str = "cube",
    speed: str = "1x",
    width: float = 200.0,
    hazard_dy: float = -15.0,
) -> Prefab:
    """Prefab tối giản: sàn block + 1 hazard nằm ở biên dưới (không bịt lane)."""
    return Prefab(
        id=pid, mode=mode, speed=speed, width=width,
        entry_y=entry_y, exit_y=exit_y,
        safe_corridor=SafeCorridor(y_min=corridor[0], y_max=corridor[1]),
        objects=[
            PrefabObject(id=8, dx=100.0, dy=0.0, color_role="fill", group_var="$G3"),
            PrefabObject(
                id=1, dx=120.0, dy=hazard_dy, color_role="hazard", group_var="$G2",
            ),
        ],
        triggers=[
            Trigger(type="pulse", dx=0.0, dy=0.0, target_group_var="$G1",
                    params={"color": "255,0,0"})
        ],
    )


def test_validate_y_continuity_error():
    lib = DictLibrary({
        "a": _make_prefab("a", 0, 0, (-20, 150)),
        # entry_y cao vọt lên so với exit_y của a -> lệch vượt ngưỡng lỗi
        "b": _make_prefab("b", 500, 500, (480, 650)),
    })
    result = validate_sequence(["a", "b"], library=lib)
    assert not result.ok
    assert any("lệch Y" in i.message and i.severity == "error" for i in result.issues)


def test_validate_corridor_no_overlap_error():
    lib = DictLibrary({
        "a": _make_prefab("a", 0, 0, (-20, 150)),
        "b": _make_prefab("b", 0, 0, (-500, -450)),
    })
    result = validate_sequence(["a", "b"], library=lib)
    assert not result.ok
    assert any("giao nhau" in i.message for i in result.issues)


def test_corridor_clearance_detects_full_wall(library):
    """Hazard xếp kín cả chiều cao corridor -> phải báo lỗi (tường chết người)."""
    wall = Prefab(
        id="wall", mode="cube", speed="1x", width=120, entry_y=0, exit_y=0,
        safe_corridor=SafeCorridor(y_min=0, y_max=100),
        objects=[
            # khối 30x30, mỗi khối đánh dấu là hazard, phủ kín [0,100]
            PrefabObject(id=8, dx=60, dy=15, color_role="hazard", group_var="$G2"),
            PrefabObject(id=8, dx=60, dy=45, color_role="hazard", group_var="$G2"),
            PrefabObject(id=8, dx=60, dy=75, color_role="hazard", group_var="$G2"),
            PrefabObject(id=8, dx=60, dy=95, color_role="hazard", group_var="$G2"),
        ],
    )
    result = validate_sequence(["wall"], library=DictLibrary({"wall": wall}))
    assert not result.ok
    assert any("bịt kín" in i.message for i in result.issues)


# --------------------------------------------------------------------------- #
# Auto-Group ID
# --------------------------------------------------------------------------- #
def test_group_ids_unique_across_repeated_prefabs(library):
    """2 bản của cùng prefab không được dùng chung Group ID (trigger khỏi
    bắn lẫn nhau). Với prefab cube dùng G1..G4, 3 bản -> 12 nhóm độc lập."""
    level = compile_sequence(["cube_1x_ground_spikes"] * 3, library=library)
    groups: dict[int, list[float]] = {}
    for obj in level.objects:
        if obj.group is not None:
            groups.setdefault(obj.group, []).append(obj.x)

    assert len(groups) == 12, f"kỳ vọng 4 nhóm x 3 bản = 12, được {len(groups)}"
    assert all(gid >= 1 for gid in groups)

    # Mỗi nhóm chỉ nằm trọn trong một instance (span <= width prefab 360)
    for gid, xs in groups.items():
        span = max(xs) - min(xs)
        assert span <= 361 + 1e-6, (
            f"nhóm {gid} trải rộng {span:.1f} — trùm qua nhiều instance!"
        )

    # Mọi trigger nhắm đúng một nhóm đang tồn tại
    trg_targets = {t.target_group for t in level.triggers if t.target_group}
    assert trg_targets and trg_targets <= set(groups)


def test_trigger_target_matches_object_group(library):
    level = compile_sequence(["cube_1x_ground_spikes"], library=library)
    pulse = [t for t in level.triggers if t.type == "pulse"][0]
    outline_objs = [o for o in level.objects if o.color_role == "outline"]
    assert outline_objs, "prefab này phải có outline"
    assert all(o.group == pulse.target_group for o in outline_objs)


def test_group_ids_resolved_in_absolute_output(library):
    level = compile_sequence(["cube_2x_jump_hops"], library=library)
    # Trong prefab, move trigger nhắm đúng nhóm hazard
    for trig in level.triggers:
        if trig.type == "move":
            hazard_groups = {o.group for o in level.objects if o.collision == "hazard"}
            assert trig.target_group in hazard_groups


# --------------------------------------------------------------------------- #
# Màu / Z-layer / opacity
# --------------------------------------------------------------------------- #
def test_color_role_mapping(library):
    for pid in list_prefabs():
        level = compile_sequence([pid], library=library)
        for obj in level.objects:
            assert obj.color_channel == COLOR_CHANNEL_BY_ROLE[obj.color_role]
            assert abs(obj.opacity - OPACITY_BY_ROLE[obj.color_role]) < 1e-9


def test_z_layer_separation(library):
    """outline/hazard trên cùng (z_layer=4), deco chìm dưới (0), fill default (10)."""
    level = compile_sequence(["cube_1x_ground_spikes"], library=library)
    by_role: dict[str, list[int]] = {}
    for obj in level.objects:
        by_role.setdefault(obj.color_role, []).append(obj.z_layer)
    assert by_role["outline"] and all(z == Z_LAYER_BY_ROLE["outline"] for z in by_role["outline"])
    assert by_role["hazard"] and all(z == Z_LAYER_BY_ROLE["hazard"] for z in by_role["hazard"])
    assert by_role["deco"] and all(z == Z_LAYER_BY_ROLE["deco"] for z in by_role["deco"])
    assert by_role["fill"] and all(z == Z_LAYER_BY_ROLE["fill"] for z in by_role["fill"])
    # deco phải nằm ở lớp thấp nhất
    assert min(by_role["outline"]) > max(by_role["deco"])


def test_deco_opacity_reduced_and_collision_none(library):
    level = compile_sequence(["cube_1x_ground_spikes"], library=library)
    decos = [o for o in level.objects if o.color_role == "deco"]
    assert decos
    assert all(o.opacity < 0.5 for o in decos)
    assert all(o.collision == "none" for o in decos)


# --------------------------------------------------------------------------- #
# Output phẳng + toạ độ tuyệt đối
# --------------------------------------------------------------------------- #
def test_output_flat_absolute_coords(library):
    level = compile_sequence(
        ["cube_1x_ground_spikes", "ship_1x_slalom"], library=library, start_x=100
    )
    assert level.objects and level.triggers and level.segments
    # Toạ độ tuyệt đối: object đầu tiên của segment 2 nằm sau segment 1
    seg1 = level.segments[0]
    seg2 = level.segments[1]
    assert seg2.x_start >= seg1.x_end - 1e-9
    assert all(o.x >= 100 - 1e-9 for o in level.objects)
    # Liên tục Y tuyệt đối giữa các segment
    for a, b in zip(level.segments, level.segments[1:]):
        assert abs(a.exit_y_abs - b.entry_y_abs) < 1e-6


def test_auto_transition_inserted_on_large_y_gap():
    # Corridor giao nhau (cùng dải [-20,150]) nhưng entry/exit lệch Y 400
    # -> chỉ có lỗi liên tục Y, transition cứu được.
    lib = DictLibrary({
        "low": _make_prefab("low", 0, 0, (-20, 150)),
        "high": _make_prefab("high", 400, 400, (-20, 150)),
    })
    # auto_transition=True -> chèn transition (compile thành công, có "transition")
    level = compile_sequence(["low", "high"], library=lib, auto_transition=True)
    assert any(s.prefab_id.startswith("transition") for s in level.segments)
    # auto_transition=False -> compile nhưng giữ issue lệch Y (không raise)
    level2 = compile_sequence(["low", "high"], library=lib, auto_transition=False)
    assert any("lệch Y" in i.message for i in level2.issues)
    # Liên tục Y tuyệt đối vẫn được bảo đảm sau khi có transition
    for a, b in zip(level.segments, level.segments[1:]):
        assert abs(a.exit_y_abs - b.entry_y_abs) < 1e-6


def test_compile_raises_on_unresolvable(library):
    """Hai prefab với corridor tách biệt hoàn toàn -> không cứu được."""
    lib = DictLibrary({
        "a": _make_prefab("a", 0, 0, (-20, 150)),
        "b": _make_prefab("b", 0, 0, (-900, -700)),
    })
    with pytest.raises(CompileError):
        compile_sequence(["a", "b"], library=lib, auto_transition=True)


def test_sequence_in_names():
    assert "cube_1x_ground_spikes" in list_prefabs(DEFAULT_LIBRARY)