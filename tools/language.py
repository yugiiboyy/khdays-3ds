"""Sprache der Texte, die die Umwandler uebernehmen: Umgebungsvariable KHDAYS_LANG, "de" (Vorgabe) oder "en".
Sie muss zu `sprache` in optionen.txt passen. Die US-Fassung von Days hat nur Englisch und Franzoesisch."""
import os

LANG = os.environ.get("KHDAYS_LANG") or "de"
KH2, MARE, EVENT = {"de": ("gr", "gr", b"LANGUAGE_GE"), "en": ("us", "uk", b"LANGUAGE_EN")}[LANG]  # Ordner in kh2_first und in Mare
