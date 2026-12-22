"""Estimate orbital periods for a few planets around the Sun."""

from math import sqrt

DAYS_PER_YEAR = 365.25


def orbital_period(radius_au: float) -> float:
    """Return the orbital period in Earth days for a radius in AU."""
    if radius_au <= 0:
        raise ValueError("The orbital radius must be positive")
    return DAYS_PER_YEAR * sqrt(radius_au**3)


planets = {"Mercury": 0.387, "Earth": 1.0, "Mars": 1.524, "Jupiter": 5.203}

for name, radius in planets.items():
    period = orbital_period(radius)
    print(f"{name:8}  {period:7.1f} days")
