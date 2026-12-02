"""Synthetic fixtures test the summarizer, not LUMPI hardware performance."""
import unittest

from tools.summarize_test_log import read_log, summary


class TestLogTest(unittest.TestCase):
    def test_repeated_measurements_and_weighted_ack_ratio(self):
        data = read_log([
            "12:00:00 CSV,reading,1,1,2000,2,3,100,900,1,0,1200\n",
            "CSV,reading,1,2,2000,1,1,200,1800,2,1,2300\n",
            "CSV,reading,1,3,2000,0,5,0,0,4,0,100\n",
        ])
        result = summary(data)
        self.assertIn("n=2, mean=1500.0, min=1000, max=2000", result)
        self.assertIn("3/9 = 33.33%", result)
        self.assertIn("4=1", result)

    def test_nest_readings_are_not_mistaken_for_doll_readings(self):
        data = read_log([
            "CSV,reading,1,1,32000,4,1,0,5,6,200,1,1,0,1\n",
            "CSV,beat,0,60,-50,0,90000,80000,2\n",
            "CSV,beat,0,120,-50,0,90000,80000,0\n",
        ], board="nest")
        self.assertEqual(data[0]["readings"], [])
        self.assertNotIn(1, data)
        self.assertIn("heartbeat span: 60 s", summary(data))

    def test_reboots_and_missing_boot_lines_split_runs(self):
        data = read_log([
            "CSV,beat,1,60,-50,0,90000,80000\n",
            "CSV,beat,1,240,-50,0,90000,80000\n",
            "CSV,boot,1,poweron,90000\n",
            "CSV,beat,1,60,-50,0,90000,80000\n",
            "CSV,beat,1,10,-50,0,90000,80000\n",
        ])
        self.assertEqual(data[1]["runs"], [[60, 240], [60], [10]])
        self.assertEqual(data[1]["gaps"], 1)
        self.assertEqual(data[1]["boots"], 1)

    def test_no_measurements_does_not_report_perfect_results(self):
        result = summary(read_log(["CSV,boot,1,poweron,90000\n"]))
        self.assertIn("no completed AI results", result)
        self.assertIn("no transmissions logged", result)
        self.assertIn("no heartbeat records", result)
        with self.assertRaises(ValueError):
            read_log(["ESP32 starting\n"])

    def test_bad_or_duplicate_records_fail_with_line_number(self):
        for line in ["CSV,reading,1,1\n", "CSV,beat,1,bad,0,0,1,1\n",
                     "CSV,reading,1,1,2000,5,4,100,900,1,0,1200\n"]:
            with self.subTest(line=line):
                with self.assertRaisesRegex(ValueError, "line 1"):
                    read_log([line])
        reading = "CSV,reading,1,1,2000,2,3,100,900,1,0,1200\n"
        with self.assertRaisesRegex(ValueError, "line 2.*duplicate"):
            read_log([reading, reading])
        data = read_log([reading, "CSV,boot,1,poweron,90000\n", reading])
        self.assertEqual(len(data[1]["readings"]), 2)


if __name__ == "__main__":
    unittest.main()
