"""Calibration smoke test on fabricated feature rows; no audio or real labels."""
import random
import calibrate

rng = random.Random(100)
rows = []
for artist in range(32):
    for track in range(6):
        x = tuple(rng.random() for _ in calibrate.FEATURES)
        rows.append((str(artist), "diagnostic", x[0], x))
result = calibrate.evaluate(rows)
assert result["fitted_test_agreement"] > 0.98
assert result["fitted_test_agreement"] > result["baseline_test_agreement"]
assert abs(sum(result["weights"].values()) - 1) < 1e-9
print("PASS: rank calibration, group-disjoint test, normalized weights")
