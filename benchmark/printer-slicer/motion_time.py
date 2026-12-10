"""Independent fixed-profile Cartesian lookahead for paired G-code comparisons."""

from __future__ import annotations

import math


class MotionTime:
    """Integrate reachable junction speeds under prescribed constant acceleration limits."""

    def __init__(self, profile: tuple[float, float, float, float]):
        if len(profile) != 4 or not all(0 < a <= 1e7 for a in profile[:3]) or not 0 <= profile[3] <= 100:
            raise ValueError("Expected three positive accelerations and a nonnegative junction deviation")
        self.profile = profile
        self.moves = []
        self.elapsed = 0.0

    def add(self, delta: tuple[float, float, float, float], speed: float, travel: bool):
        length = math.hypot(*delta)
        if length == 0:
            return
        if not math.isfinite(speed) or speed <= 0:
            raise ValueError("A timed G-code move needs a positive feed rate")
        direction = tuple(value / length for value in delta)
        acceleration = self.profile[2 if delta[3] else int(travel)]
        entry = 0.0
        if self.moves:
            last_length, last_speed, last_accel, last_entry, last_dir = self.moves[-1]
            if bool(last_dir[3]) == bool(delta[3]):
                entry = min(speed**2, last_speed**2, last_entry + 2 * last_accel * last_length)
                dot = max(-1.0, min(1.0, sum(a * b for a, b in zip(last_dir, direction))))
                if dot < 1 - 1e-12:
                    sine = math.sqrt((1 + dot) / 2)
                    entry = min(entry, min(acceleration, last_accel) * self.profile[3] * sine / (1 - sine))
        self.moves.append((length, speed, acceleration, entry, direction))

    def stop(self):
        """Finish the buffered moves at rest, as required at a barrier or the end of the file."""
        exit_squared = 0.0
        for length, speed, acceleration, entry, _ in reversed(self.moves):
            entry = min(entry, exit_squared + 2 * acceleration * length)
            peak_squared = min(speed**2, (entry + exit_squared) / 2 + acceleration * length)
            peak = math.sqrt(peak_squared)
            cruise = max(0.0, length - (2 * peak_squared - entry - exit_squared) / (2 * acceleration))
            self.elapsed += (2 * peak - math.sqrt(entry) - math.sqrt(exit_squared)) / acceleration + cruise / peak
            exit_squared = entry
        self.moves.clear()
