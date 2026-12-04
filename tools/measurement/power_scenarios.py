#!/usr/bin/env python3
"""Explicit wall-power/tariff scenarios; never substitute product specs for measurements."""

import argparse
import json
from decimal import Decimal


def positive(raw, label):
    value = Decimal(str(raw))
    if not value.is_finite() or value <= 0:
        raise ValueError(f"{label} must be positive and finite")
    return value


def nonnegative(raw, label):
    value = Decimal(str(raw))
    if not value.is_finite() or value < 0:
        raise ValueError(f"{label} must be nonnegative and finite")
    return value


def scenarios(watts, basis, tariffs, accepted_difficulty_per_hour=None,
              revenue_usd_per_difficulty=None):
    if basis not in ("measured_wall", "assumed_wall"):
        raise ValueError("basis must be measured_wall or assumed_wall")
    wall_watts = positive(watts, "wall watts")
    energy_kwh_day = wall_watts * Decimal(24) / Decimal(1000)
    if (accepted_difficulty_per_hour is None) != (revenue_usd_per_difficulty is None):
        raise ValueError("both accepted rate and revenue/unit are needed for profit")
    revenue_day = None
    if accepted_difficulty_per_hour is not None:
        revenue_day = nonnegative(accepted_difficulty_per_hour, "accepted rate") * Decimal(24) * nonnegative(
            revenue_usd_per_difficulty, "revenue/unit")
    rows = []
    for raw_tariff in tariffs:
        tariff = positive(raw_tariff, "tariff")
        electricity = energy_kwh_day * tariff
        rows.append({
            "tariff_usd_per_kwh": str(tariff),
            "electricity_usd_per_day": str(electricity),
            "revenue_usd_per_day": None if revenue_day is None else str(revenue_day),
            "margin_usd_per_day": None if revenue_day is None else str(revenue_day - electricity),
        })
    return {
        "power_basis": basis,
        "wall_watts": str(wall_watts),
        "electricity_kwh_per_day": str(energy_kwh_day),
        "break_even_tariff_usd_per_kwh": None if revenue_day is None else str(revenue_day / energy_kwh_day),
        "scenarios": rows,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--watts", required=True)
    parser.add_argument("--basis", required=True, choices=("measured_wall", "assumed_wall"))
    parser.add_argument("--tariffs", required=True, help="comma-separated USD/kWh")
    parser.add_argument("--accepted-difficulty-per-hour")
    parser.add_argument("--revenue-usd-per-difficulty")
    args = parser.parse_args()
    result = scenarios(args.watts, args.basis, args.tariffs.split(","),
                       args.accepted_difficulty_per_hour, args.revenue_usd_per_difficulty)
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
