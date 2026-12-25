#!/usr/bin/env python3
"""Developer-only rank calibration; stdlib Python, never installed in WaveCue.

Join a local numeric scan CSV with reference metadata CSV (track,artist,genre,reference).
Reference values must be comparable within genre, and cleared for the intended use.
No audio files are read, and there is no network access.
"""
import argparse
import collections
import csv
import json
import math
import random
import sys

FEATURES = ("attack_rate", "attack_strength", "bass_share", "upper_share", "density")
BASE = (0.30, 0.25, 0.15, 0.15, 0.15)


def load(scan, reference):
    with open(reference, encoding="utf-8-sig", newline="") as f:
        indexed = {}
        for row in csv.DictReader(f):
            key = row["track"]
            if key in indexed:
                raise ValueError("duplicate reference track: " + key)
            label = float(row["reference"])
            artist = row["artist"].strip().casefold()
            genre = row["genre"].strip().casefold()
            if not artist or not genre or not math.isfinite(label) or not 0 <= label <= 1:
                raise ValueError("invalid reference: " + key)
            indexed[key] = (artist, genre, label)
    rows = []
    seen = set()
    with open(scan, encoding="utf-8-sig", newline="") as f:
        for row in csv.DictReader(f):
            name = row["track"]
            if name in seen:
                raise ValueError("duplicate scan track: " + name)
            seen.add(name)
            if row["valid"] != "1" or name not in indexed:
                continue
            x = tuple(float(row[feature]) for feature in FEATURES)
            if any(not math.isfinite(v) or not 0 <= v <= 1 for v in x):
                raise ValueError("invalid features: " + name)
            artist, genre, label = indexed[name]
            rows.append((artist, genre, label, x))
    return rows


def make_pairs(rows, limit, seed):
    """Deterministic bounded within-genre pairs, excluding near-equal labels."""
    by_genre = collections.defaultdict(list)
    for row in rows:
        by_genre[row[1]].append(row)
    rng = random.Random(seed)
    groups = [g for g in by_genre.values() if len(g) >= 2]
    rng.shuffle(groups)
    if not groups:
        return []
    seen = set()
    pairs = []
    for _ in range(limit * 30):
        if len(pairs) >= limit:
            break
        g = rng.choice(groups)
        a, b = rng.sample(g, 2)
        if abs(a[2] - b[2]) < 0.05:
            continue
        hi, lo = (a, b) if a[2] > b[2] else (b, a)
        key = (hi, lo)
        if key in seen:
            continue
        seen.add(key)
        pairs.append(tuple(h - l for h, l in zip(hi[3], lo[3])))
    return pairs


def dot(w, pair):
    return sum(x * y for x, y in zip(w, pair))


def agreement(w, pairs):
    margins = [dot(w, pair) for pair in pairs]
    return sum(1 if m > 1e-9 else 0.5 if m >= -1e-9 else 0 for m in margins) / len(margins)


def loss(w, pairs):
    # Positive margin means correct relative order. Smooth pairwise loss.
    return sum(math.log1p(math.exp(-6 * dot(w, pair))) for pair in pairs) / len(pairs)


def fit(pairs):
    """Simple deterministic simplex coordinate search, no external libraries."""
    weights = list(BASE)
    best = loss(weights, pairs)
    for step in (0.1, 0.05, 0.025, 0.01):
        for _ in range(40):
            chosen = None
            for i in range(len(weights)):
                if weights[i] + 1e-9 < step:
                    continue
                for j in range(len(weights)):
                    if i == j:
                        continue
                    candidate = weights.copy()
                    candidate[i] -= step
                    candidate[j] += step
                    trial = loss(candidate, pairs)
                    if trial < best - 1e-8:
                        best, chosen = trial, candidate
            if chosen is None:
                break
            weights = chosen
    return [max(0.0, w) for w in weights]


def evaluate(rows, seed=371):
    artists = sorted({row[0] for row in rows})
    if len(rows) < 40 or len(artists) < 8:
        raise ValueError("need at least 40 matched tracks from 8 artists; more is strongly recommended")
    rng = random.Random(seed)
    rng.shuffle(artists)
    test_artists = set(artists[:max(2, round(len(artists) * 0.25))])
    train = [row for row in rows if row[0] not in test_artists]
    test = [row for row in rows if row[0] in test_artists]
    train_pairs = make_pairs(train, 4000, seed + 1)
    test_pairs = make_pairs(test, 10000, seed + 2)
    if len(train_pairs) < 30 or len(test_pairs) < 20:
        raise ValueError("insufficient distinct within-genre label pairs in artist-disjoint split")
    weights = fit(train_pairs)
    return {
        "matched_tracks": len(rows),
        "train_tracks": len(train),
        "test_tracks": len(test),
        "train_artists": len(artists) - len(test_artists),
        "test_artists": len(test_artists),
        "train_pairs": len(train_pairs),
        "test_pairs": len(test_pairs),
        "baseline_test_agreement": agreement(BASE, test_pairs),
        "fitted_test_agreement": agreement(weights, test_pairs),
        "density_only_test_agreement": agreement([0, 0, 0, 0, 1], test_pairs),
        "weights": dict(zip(FEATURES, weights)),
        "seed": seed,
        "note": "Exploratory fit only. Do not adopt without a larger independent, genre-stratified test."
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("scan")
    parser.add_argument("reference")
    parser.add_argument("--seed", type=int, default=371)
    args = parser.parse_args()
    try:
        print(json.dumps(evaluate(load(args.scan, args.reference), args.seed), indent=2))
    except (OSError, ValueError, KeyError) as err:
        print(str(err), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
