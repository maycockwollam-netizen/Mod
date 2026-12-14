"""Task classifier (compat, GD backend) — luôn MAX, đơn giản."""

from __future__ import annotations

import enum
from abc import ABC, abstractmethod
from dataclasses import dataclass


class TaskComplexity(enum.Enum):
    SIMPLE = "simple"
    COMPLEX = "complex"


@dataclass(frozen=True)
class Classification:
    complexity: TaskComplexity
    rationale: str = ""


class TaskClassifier(ABC):
    @abstractmethod
    def classify(self, prompt: str) -> Classification:
        raise NotImplementedError


class DefaultClassifier(TaskClassifier):
    def classify(self, prompt: str) -> Classification:
        return Classification(TaskComplexity.COMPLEX, "mặc định MAX")