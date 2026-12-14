"""kinetic_sdk (compat GD backend) — subset tối thiểu để chạy ``subagent``.

Chỉ mang: agent (loop gọn nhẹ), llm (litellm), tool, security, event,
conversation, workspace (min), skills (tên mẫu), files (stub). Các module
nặng (browser, egress, mcp, otel, crypto, cli, rust, journal,
checkpoint_store, memory_wiring) CỐ Ý không mang theo.
"""

from kinetic_sdk.agent import (
    Agent,
    AgentMode,
    AsyncAgent,
    Classification,
    DefaultClassifier,
    TaskClassifier,
    TaskComplexity,
    agent_id_for,
    set_agent_id,
)
from kinetic_sdk.llm import (
    AsyncLLMClient,
    LLMClient,
    LiteLLMClient,
    LLMResponse,
    Message,
    StreamEvent,
    ToolCall,
)
from kinetic_sdk.security.policy import (
    AllowListPolicy,
    PermissivePolicy,
    PermissionDecision,
    PermissionPolicy,
)
from kinetic_sdk.tool.base import Tool, ToolResult
from kinetic_sdk.tool.registry import ToolRegistry

# Cho phép `import kinetic_sdk.subagent` sau `import kinetic_sdk`.
from kinetic_sdk import subagent  # noqa: E402,F401

__all__ = [
    "Agent", "AsyncAgent", "AgentMode",
    "Classification", "TaskComplexity", "TaskClassifier", "DefaultClassifier",
    "agent_id_for", "set_agent_id",
    "LLMClient", "LiteLLMClient", "AsyncLLMClient", "LLMResponse",
    "Message", "StreamEvent", "ToolCall",
    "Tool", "ToolResult", "ToolRegistry",
    "PermissivePolicy", "AllowListPolicy", "PermissionPolicy", "PermissionDecision",
    "subagent",
]