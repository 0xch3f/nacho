"""Speech to text with whisper.cpp, on this Mac. Audio is never written to disk or sent anywhere."""
import asyncio
import logging
import os
import re
from concurrent.futures import ThreadPoolExecutor

from . import config

log = logging.getLogger("nacho")
MODEL = os.environ.get("NACHO_MODEL", "small.en")


class Voice:
    def __init__(self, model=MODEL):
        self.name, self.model = model, None
        self.pool = ThreadPoolExecutor(1)

    def _load(self):
        if not self.model:
            from pywhispercpp.model import Model
            d = os.path.join(config.HOME, "models")
            os.makedirs(d, exist_ok=True)
            self.model = Model(self.name, models_dir=d, redirect_whispercpp_logs_to=None, print_progress=False, print_realtime=False)
        return self.model

    def warm(self):
        if not self.model:
            self.pool.submit(self._load)

    async def transcribe(self, pcm, names=()):
        return await asyncio.get_event_loop().run_in_executor(self.pool, self._run, pcm, list(names))

    def _run(self, pcm, names):
        import numpy as np
        a = np.frombuffer(pcm[: len(pcm) // 2 * 2], dtype="<i2").astype("float32") / 32768
        if len(a) < 16000 * .3:
            return ""
        a = a - a.mean()
        peak = float(np.percentile(np.abs(a), 99.7))
        if peak < .004:                       # silence: whisper invents words for it
            return ""
        a = np.clip(a * min(.7 / peak, 40), -1, 1)
        if len(a) < 16000 * 1.2:              # whisper wants at least a second
            a = np.pad(a, (0, int(16000 * 1.2) - len(a)))
        hint = "A developer talking to a coding agent about " + ", ".join(names or ["their project"]) + "."
        segs = self._load().transcribe(a, initial_prompt=hint, language="en")
        text = " ".join(s.text.strip() for s in segs)
        return re.sub(r"\s+", " ", re.sub(r"[\[(][^\])]*[\])]", "", text)).strip()
