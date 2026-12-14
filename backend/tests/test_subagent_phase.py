"""Test AllowListPolicy + module subagent (audit, tools allowlist, guard)."""

from __future__ import annotations

from kinetic_sdk.agent.agent import Agent
from kinetic_sdk.security.policy import AllowListPolicy, PermissivePolicy
from kinetic_sdk.subagent import SpawnBudget, SubagentSpec, run_subagent
from compiler_phase import (
    InjectSectionFxTool,
    InspectPrefabTool,
    SearchPrefabsTool,
)
from conftest import FakeLLM


# --------------------------------------------------------------------------- #
# AllowListPolicy
# --------------------------------------------------------------------------- #
def test_allow_list_default_denies_all():
    policy = AllowListPolicy()
    assert policy.check("search_prefabs", {}).allowed is False
    assert policy.check("anything", {}).allowed is False


def test_allow_list_allow_one_deny_others():
    policy = AllowListPolicy(always_allow=["search_prefabs"])
    assert policy.check("search_prefabs", {}).allowed is True
    assert policy.check("inject_section_fx", {}).allowed is False


def test_allow_list_requires_confirmation_pattern():
    policy = AllowListPolicy(
        always_allow=["any"],
        require_confirmation_patterns={"any": ['"force": true']},
    )
    ok = policy.check("any", {"force": True})
    assert ok.allowed is True
    assert ok.requires_confirmation is True
    plain = policy.check("any", {"force": False})
    assert plain.requires_confirmation is False


# --------------------------------------------------------------------------- #
# Subagent: audit + tools allowlist + deny
# --------------------------------------------------------------------------- #
def test_subagent_audit_records_spawn_and_finish():
    fake = FakeLLM([
        {"kind": "tool", "id": "c1", "name": "inspect_prefab",
         "args": {"prefab_id": "cube_1x_ground_spikes"}},
        {"kind": "text", "content": "Xong rồi."},
    ])
    parent = Agent(llm=fake, tools=[InspectPrefabTool()],
                   permission_policy=PermissivePolicy())
    result = run_subagent(
        parent,
        SubagentSpec(name="layout", system_prompt="layout", description="x",
                     tools=("inspect_prefab",)),
        "làm layout",
        SpawnBudget(),
    )
    assert result.status.value == "success"
    assert result.final_message == "Xong rồi."
    events = [e["event"] for e in parent.audit_logger.entries
              if e["event"].startswith("subagent")]
    assert "subagent_spawn" in events
    assert "subagent_finished" in events


def test_subagent_tools_allowlist_restricts():
    """spec.tools chỉ cho 'inject_section_fx'; search_prefabs không nằm trong child."""
    fake = FakeLLM([
        {"kind": "tool", "id": "c1", "name": "search_prefabs", "args": {"mode": "cube"}},
        {"kind": "text", "content": "Đã xử lý."},
    ])
    parent = Agent(
        llm=fake,
        tools=[SearchPrefabsTool(), InjectSectionFxTool()],
        permission_policy=PermissivePolicy(),
    )
    result = run_subagent(
        parent,
        SubagentSpec(name="fx", system_prompt="fx", description="x",
                     tools=("inject_section_fx",)),
        "rải fx",
        SpawnBudget(),
    )
    assert result.status.value == "success"
    assert result.final_message == "Đã xử lý."


def test_subagent_tool_denied_by_allow_list():
    """AllowListPolicy deny mọi tool -> subagent vẫn chạy (call bị từ chối)."""
    fake = FakeLLM([
        {"kind": "tool", "id": "c1", "name": "inspect_prefab", "args": {"prefab_id": "x"}},
        {"kind": "text", "content": "Mọi call đều bị chặn."},
    ])
    parent = Agent(llm=fake, tools=[InspectPrefabTool()],
                   permission_policy=AllowListPolicy())
    result = run_subagent(
        parent,
        SubagentSpec(name="layout", system_prompt="layout", description="x"),
        "t",
        SpawnBudget(),
    )
    assert result.status.value == "success"
    assert result.final_message == "Mọi call đều bị chặn."
    assert parent.permission_policy.check("inspect_prefab", {}).allowed is False