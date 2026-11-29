"""Generate labeled discrete note controls and performance Q-Link assignments."""

import json
from pathlib import Path
import sys
from build import prepare_sdk


def main():
    project = Path(__file__).resolve().parent
    sys.path.insert(0, str(prepare_sdk() / "tools"))
    import gen_ui as ui

    skins = project / "skins"
    params = project / "build" / "params.json"
    tui_path, qlinks_path = ui.generate(str(params), str(project / "ui.json"), str(skins),
                                       kit_cache=str(project / "build"))
    # Obj preserves the SDK's intentionally repeated version fields.
    tui = json.loads(Path(tui_path).read_text(), object_pairs_hook=ui.Obj)

    def field(obj, name):
        return next(value for key, value in obj if key == name)

    def set_field(obj, name, value):
        index = next(i for i, (key, _) in enumerate(obj) if key == name)
        obj[index] = (name, value)

    (skins / "ready-led.png").unlink(missing_ok=True)
    data = field(tui, "pageData")
    tabs = field(data, "tabs")
    notes = tabs[-1]
    if field(notes, "tabName") != "NOTES":
        raise ValueError("NOTES must be the last page")
    parameters = ui.load_params(str(params))
    pitch_names = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]
    labels = [pitch_names[n % 12] + str(n // 12 - 2) for n in range(128)]
    replacements = field(data, "replacementStrings")
    for parameter in parameters:
        if parameter.name.endswith(" Note"):
            replacements.append(ui.obj(("key", parameter.handle), ("value", labels)))
    positions = {"PLAY": (0, 0), "HUMANIZE": (0, 1), "KIT": (1, 0),
                 "DRUMS": (2, 0), "CYMBALS": (3, 0), "ACCENT": (4, 0), "NOTES": (5, 0)}
    for tab in tabs:
        key, sub = positions[field(tab, "tabName")]
        set_field(tab, "fnKeyIndex", key)
        set_field(tab, "fnKeySubIndex", sub)
    Path(tui_path).write_text(ui.dump_json(tui) + "\n", encoding="utf-8")
    qlinks = json.loads(Path(qlinks_path).read_text(), object_pairs_hook=ui.Obj)
    screen = field(field(qlinks, "Screen Mode Q-Links"), "map")
    if len(screen) != len(tabs):
        raise ValueError("Touch and Q-Link tabs must match")
    for tab, mapping in zip(tabs, screen):
        set_field(mapping, "Tab", field(tab, "fnKeyIndex") + 1)
        set_field(mapping, "SubTab", field(tab, "fnKeySubIndex") + 1)
    names = ["Master", "Kick Level", "Snare Level", "CHat Level",
             "Splash Level", "Vel Response", "Cowbell Level", "China Level",
             "Level Random", "Pitch Random", "Late Random", "OHat Level",
             "LTom Level", "HTom Level", "Ride Level", "Crash Level"]
    indices = {p.name: p.index for p in parameters}
    field(qlinks, "Program Mode Q-Links")[:] = [
        (f"Q-Link {i + 1}", indices[name]) for i, name in enumerate(names)]
    Path(qlinks_path).write_text(ui.dump_json(qlinks) + "\n", encoding="utf-8")
    print("HUMANIZE uses PLAY sub-tab 2; NOTES remains the rightmost screen button.")


if __name__ == "__main__":
    main()
