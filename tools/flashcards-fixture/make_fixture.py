"""Writes a hand-made flash-card SD fixture for testing without a bridge.

Usage: python make_fixture.py <output dir>
Copy the output's .flashcards folder to the root of the SD card.
The files use the bridge API shapes: decks.json is a /decks response and each
cache/<deck_id>.jsonl line is one card from /cards/next.
"""

import json
import sys
from pathlib import Path

TAGALOG = 1700000000001
PHRASES = 1700000000002

WORDS = [
    ("bahay", "house; home"),
    ("araw", "sun; day"),
    ("gabí", "night"),
    ("salamat", "thank you"),
    ("kumusta", "how are you? (from Spanish ¿cómo está?)"),
    ("pagkain", "food"),
    ("tubig", "water"),
    ("niño", "child (from Spanish; rare in everyday Tagalog)"),
    ("señorita", "miss; young lady"),
    ("mabuhay", "long live; welcome"),
    ("kain", "eat"),
    ("inúmin", "to drink (something)"),
    ("maganda", "beautiful"),
    ("malakí", "big"),
    ("maliít", "small"),
    ("bukas", "tomorrow; open"),
    ("kahapon", "yesterday"),
    ("ngayón", "now; today"),
    ("pamilya", "family"),
    ("kaibigan", "friend"),
]

SPECIAL = [
    ("pakikisama",
     "getting along with others\n\nA core Filipino value: keeping good relations in a group, "
     "sometimes by going along with the majority.\n\nRelated: kapwa (shared identity), "
     "hiya (sense of propriety), utang na loob (debt of gratitude).\n\n"
     "Example: Dahil sa pakikisama, sumama siya sa kanila kahit pagod na siya. "
     "(Out of pakikisama, he went with them even though he was already tired.)"),
    ("ito", " "),
    ("", "a card whose front is empty"),
    ("Isang napakahabang tanong na walang puwang sa gitna para subukan ang paghahati: "
     "pinakamaimpluwensyangpinakamagagandangsalitangTagalog",
     "a long prompt with an unbreakable word"),
]

QUEUES = ["new", "learning", "review"]
INTERVALS = [
    {"again": "1m", "hard": "6m", "good": "10m", "easy": "4d"},
    {"again": "10m", "hard": "15m", "good": "1d", "easy": "3d"},
    {"again": "10m", "hard": "2d", "good": "5d", "easy": "12d"},
]


def card(n, front, back, deck_offset):
    q = n % 3
    return {
        "card_id": 1712345600000 + deck_offset + n,
        "note_id": 1712345500000 + deck_offset + n,
        "mod": 1733612000 + n,
        "queue": QUEUES[q],
        "front": front,
        "back": back,
        "has_media": False,
        "truncated": False,
        "next_intervals": INTERVALS[q],
    }


def main():
    out = Path(sys.argv[1] if len(sys.argv) > 1 else "out") / ".flashcards"
    (out / "cache").mkdir(parents=True, exist_ok=True)
    tagalog = [card(i, f, b, 0) for i, (f, b) in enumerate(WORDS + SPECIAL)]
    phrases = [card(i, f, b, 1000) for i, (f, b) in enumerate([
        ("Magandang umaga", "Good morning"),
        ("Magandang gabí", "Good evening"),
        ("Paalam", "Goodbye"),
        ("Ingat ka", "Take care"),
    ])]
    decks = {"decks": [
        {"id": TAGALOG, "name": "Tagalog::My words", "due": {"new": 8, "learning": 8, "review": 8}},
        {"id": PHRASES, "name": "Tagalog::Phrases", "due": {"new": 2, "learning": 1, "review": 1}},
    ]}
    (out / "decks.json").write_text(json.dumps(decks, ensure_ascii=False), encoding="utf-8")
    for deck_id, cards in ((TAGALOG, tagalog), (PHRASES, phrases)):
        lines = "".join(json.dumps(c, ensure_ascii=False) + "\n" for c in cards)
        (out / "cache" / f"{deck_id}.jsonl").write_text(lines, encoding="utf-8", newline="\n")
    print(f"wrote {len(tagalog)} + {len(phrases)} cards to {out}")


if __name__ == "__main__":
    main()
