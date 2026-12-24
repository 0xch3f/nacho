from .base import Agent, Ask, Event, Question, Reply
from .claude import Claude
from .codex import Codex
from .gemini import Gemini

AGENTS = {a.name: a for a in (Claude(), Codex(), Gemini())}
