import unittest
from decimal import Decimal
from power_scenarios import scenarios


class PowerScenarioTests(unittest.TestCase):
    def test_assumption_is_labeled_and_no_profit_without_revenue(self):
        result = scenarios(120, "assumed_wall", ["0.10", "0.20"])
        self.assertEqual(result["electricity_kwh_per_day"], "2.88")
        self.assertEqual(result["scenarios"][1]["electricity_usd_per_day"], "0.5760")
        self.assertIsNone(result["scenarios"][1]["margin_usd_per_day"])

    def test_measured_break_even_and_bad_basis(self):
        result = scenarios(100, "measured_wall", ["0.20"], "60", "0.001")
        self.assertEqual(Decimal(result["break_even_tariff_usd_per_kwh"]), Decimal("0.6"))
        self.assertEqual(Decimal(result["scenarios"][0]["margin_usd_per_day"]), Decimal("0.96"))
        with self.assertRaises(ValueError):
            scenarios(100, "product_spec", ["0.2"])

    def test_zero_work_still_has_electricity_cost(self):
        result = scenarios(100, "measured_wall", ["0.20"], "0", "0.001")
        self.assertEqual(Decimal(result["break_even_tariff_usd_per_kwh"]), Decimal("0"))
        self.assertEqual(Decimal(result["scenarios"][0]["margin_usd_per_day"]), Decimal("-0.48"))


if __name__ == "__main__":
    unittest.main()
