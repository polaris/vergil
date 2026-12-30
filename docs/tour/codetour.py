"""Generates .tours/vergil.tour, the VS Code CodeTour version of docs/tour/tour.typ.

Each step is anchored by a pattern (an escaped piece of text on its line), so that it follows
the code when lines move. The line number is included as well, and checked against the pattern
here: an anchor that does not exist, or is found on more than one line, stops the script.

Run from anywhere after changing the steps below, or after moving code they point at:
    python3 docs/tour/codetour.py
"""
import json
import pathlib
import re
import sys

ROOT = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else pathlib.Path(__file__).resolve().parents[2]

SPECIAL = set("\\^$.|?*+()[]{}/")


def escape(text):
    """`text` as a JavaScript regular expression, which CodeTour uses."""
    return "".join("\\" + c if c in SPECIAL else c for c in text)


def step(path, anchor, title, description):
    text = (ROOT / path).read_text(encoding="utf-8")
    pattern = escape(anchor)
    lines = [text[: m.start()].count("\n") + 1 for m in re.finditer(pattern, text)]
    if len(lines) != 1:
        raise SystemExit(f"{path}: anchor found on {len(lines)} lines instead of one: {anchor}")
    return {"file": path, "line": lines[0], "pattern": pattern, "title": title, "description": description.strip()}


def text_step(title, description):
    return {"title": title, "description": description.strip()}


def run(test):
    """A line that builds and runs a test when it is clicked."""
    name = test.replace(",", "\\,")   # a bare comma separates two patterns in Catch2
    return ('>> cmake --build --preset conan-release --target vergil_tests'
            f' && ./build/build/Release/tests/vergil_tests "{name}"')


steps = [
    text_step("Willkommen", """
# Vergil: Geführte Tour durch Code und Konfiguration

Diese Tour folgt einem Block von 240 Frames vom Mikrofon des Senders bis zum Lautsprecher eines Empfängers. Danach kommen Steuerung, Einmessen, Konfiguration und Tests. Sie hat **28 Stationen** in sechs Etappen:

1. **Vom Mikrofon ins Netz** (Station 1–5): Paketkopf, Callback, Zeitfilter, Sendethread, Parität
2. **Aus dem Netz in den Ring** (6–10): Phasen, Prüfen, Warten, Reparieren, Ablegen
3. **Zur richtigen Zeit** (11–17): Uhrenabgleich, Zeitachse, Regelkreis, Resampler
4. **Finden, bedienen, einmessen** (18–21): Suche, Lautstärke, Kalibrierung
5. **Konfiguration und Betrieb** (22–25): Einstellungen, Build, Installation, Dienst
6. **Woher wissen wir, dass es stimmt?** (26–28): Unit-Test, Smoke-Test, CI

Jede Station sagt, **worauf du achten** sollst, und endet mit einer **Frage**. Die Antwort steht am Anfang der nächsten Station.

Wenn du Vergil nur betreiben willst, nimm die Stationen 1, 6 und 18 bis 25. Für Klang und Genauigkeit sind vor allem 11 bis 17 wichtig.

Dieselbe Tour gibt es als PDF mit Code-Auszügen und Routenbild (`docs/tour/tour.typ`). Ausführlich, mit Begründungen und Diagrammen, steht alles im Systemhandbuch (`docs/handbuch/handbuch.typ`). Beide baust du so:

>> typst compile --root . docs/tour/tour.typ && typst compile --root . docs/handbuch/handbuch.typ

Unter **Ausprobieren** steht meist eine Änderung, die einen bestimmten Test scheitern lässt. So siehst du, wozu eine Zeile da ist. Nimm die Änderung danach wieder zurück. Dafür muss das Projekt einmal eingerichtet sein, siehe `README.md`.
"""),

    # ------------------------------------------------------------------------- Etappe I
    step("include/audio_packet.h", "/// Wire layout, big endian:", "1 · Der Vertrag: der Kopf eines Pakets", """
**Etappe I: Vom Mikrofon ins Netz.** Jeder Block Ton bekommt einen genauen Zeitpunkt, und er muss den Rechner verlassen, ohne dass der Audiotreiber je warten muss.

Der Ton kommt ohne Verbindung und ohne Rückfrage an. Alles, was ein Empfänger über einen Block wissen muss, steht in diesen 36 Bytes davor.

**Worauf achten**
- `t` sagt nicht, wann der Ton aufgenommen wurde, sondern **wann er zu hören sein soll**. Der Zeitpunkt gilt für alle Empfänger. Sie müssen nichts voneinander wissen und spielen trotzdem gleichzeitig.
- Das Tonformat steht in **jedem** Paket. Ein Empfänger kann mitten im Strom einsteigen. Das kostet 6 Bytes je Paket.
- `session` ist für jeden Strom neu. Daran erkennt ein Empfänger, dass eine neue Zeitachse beginnt.
- Der Kopf ist big endian, wie im Netz üblich. Die Abtastwerte dahinter sind little endian, weil fast alle Rechner so arbeiten.

**Frage:** Version 1 des Protokolls trug in `t` den Zeitpunkt der Aufnahme. Warum spielen mehrere Räume damit nicht im Takt, selbst wenn alle Uhren gleich gehen?

*Handbuch: Kapitel 4 „Die Protokolle“, Abschnitt „Audiopakete“.*
"""),
    step("sender/sender.cpp", "void onCapture(void* user", "2 · Der Callback: stempeln und ablegen", """
*Antwort zu 1:* Das Paket sagt dann niemandem, wann der Ton zu hören sein soll. Jeder Empfänger verzögert ihn um so viel, wie sein eigener Puffer gerade verlangt. Jetzt steht die Latenz einmal beim Sender und gilt sofort für alle.

---

Vergil bittet den Audiotreiber um 240 Frames je Aufruf. Bei 48 kHz läuft diese Funktion also alle 5 ms, und zwar auf einem Thread, der nicht warten darf.

**Worauf achten**
- **Erst die Zeit, dann alles andere.** `trackCaptureClock` steht vor den Fällen, in denen ein Paket verworfen wird. So läuft die Zeitachse weiter, auch wenn ein Block ausfällt.
- Der Stempel ist der geglättete Aufnahmezeitpunkt plus die Latenz, in Nanosekunden der Masterzeit.
- Kein Socket, keine Speicheranforderung, kein Lock. Das Paket entsteht direkt in einem Platz des Rings (`claim`, `commit`). Danach wird nur noch der Sendethread geweckt.
- Ist der Ring voll, fällt das Paket aus, aber `sequence` zählt trotzdem weiter. Die Empfänger sehen also eine Lücke.

**Frage:** Was wäre bei den Empfängern falsch, wenn `++s.sequence` im Fall des vollen Rings fehlte?

*Handbuch: Kapitel 6 „Der Sender“, Abschnitte „Der Callback“ und „Die Latenz“.*
"""),
    step("include/time_filter.h", "void update(double t) noexcept {", "3 · Das Zeitfilter: aus Zittern wird eine Linie", """
*Antwort zu 2:* Zwei Pakete lägen im Ring direkt hintereinander, obwohl zwischen ihnen 5 ms fehlen, und alles danach stünde 5 ms zu früh. Mit der Lücke in der Nummer füllt der Empfänger die 5 ms mit Stille, und die Zeitachse stimmt weiter.

---

**Worauf achten**
- Das Filter vergleicht jeden Callback mit seiner eigenen Vorhersage `t1_`. Vom Fehler übernimmt es nur einen kleinen Teil: `b_` verschiebt den nächsten Zeitpunkt, `c_` die geschätzte Periodendauer.
- Kommt ein Callback mehr als 20 ms zu spät, war der Rechner beschäftigt. Über die Soundkarte sagt das nichts, also folgt das Filter dem Wert nicht.
- Bleibt der Abstand zur Linie 50 ms lang etwa gleich, sind wirklich Frames verloren gegangen. Das meldet `lost()`, ebenso Callbacks, die mehr als 20 ms zu früh kommen: Dann liegt die Linie selbst falsch.
- Gemessen wird die **vergangene Zeit**, nicht die Zahl der Callbacks. Nach einer Stockung laufen nämlich alle aufgestauten auf einmal, und der Abstand schrumpft sofort.

**Ausprobieren:** Setze `kLateSeconds` auf `1.0`. Dieser Test scheitert dann, weil verspätete Callbacks voll zählen und die Linie verbiegen:

""" + run("late callbacks at any time of the start do not bend the line") + """

**Frage:** Warum darf `e2_`, die geschätzte Periodendauer, höchstens um 0,5 % vom Nennwert abweichen?

*Handbuch: Kapitel 2 „Grundlagen“, Abschnitt „Zittern und Glätten: das Zeitfilter“; Kapitel 6, Abschnitte „Das Zeitfilter in der Praxis“ und „Verspätete Callbacks“.*
"""),
    step("include/time_filter.h", "double count(double t) noexcept {", "3b · Was ein verspäteter Callback zählt", """
Ein beschäftigter Rechner ruft Callbacks zu spät auf, aber nie zu früh. Deshalb zählt von einer Verspätung höchstens eine halbe Millisekunde (`kLateSeconds`), von einem zu frühen Callback dagegen der ganze Fehler.

Zwei Ausnahmen stecken in dieser Funktion:
- Was zuletzt **alle** Callbacks gemeinsam zu spät waren (`least_`), zählt ganz. Dann hat die Soundkarte ein wenig Ton verloren.
- Callbacks desselben Augenblicks zählen als einer, mit ihrem Mittelwert. Manche Geräte verlangen mehr als einen Block auf einmal.
"""),
    step("sender/sender.cpp", "s.timeFilter.update(t);", "3c · So benutzt der Sender das Filter", """
Jeder Callback gibt dem Filter seine Uhrzeit und bekommt den geglätteten Zeitpunkt zurück.

Meldet das Filter verlorene Frames, beginnt der Sender eine neue Session. Die Empfänger sehen das am Kopf des nächsten Pakets und richten sich neu aus.
"""),
    step("sender/sender.cpp", "// The send thread's body; returns once stop() is called.", "4 · Der Sendethread", """
*Antwort zu 3:* Keine Soundkarte liegt so weit daneben, ein größerer Wert wäre also ein Irrtum. Außerdem könnten die Empfänger gar nicht folgen: Ihr Regelkreis korrigiert ebenfalls höchstens 0,5 %.

---

**Worauf achten**
- Der Thread schläft, bis der Callback ihn weckt, und leert dann den Ring. Kommt er einmal zu spät an die Reihe, holt die innere Schleife alles nach.
- `front()` gibt einen Zeiger in den Ring heraus, und `pop()` gibt den Platz erst nach dem Senden frei. Zwischen Callback und Socket wird das Paket nicht noch einmal kopiert.
- Ein Fehler beim Senden wird gezählt und sonst ignoriert. Das nächste Paket kommt in 5 ms, und mit Verlusten können die Empfänger umgehen.

**Frage:** Warum wird die Parität hier berechnet und nicht schon im Callback?

*Handbuch: Kapitel 6, Abschnitt „Der Sendethread“.*
"""),
    step("sender/sender.cpp", "// Producer first, then the consumer it feeds.", "4b · Das geordnete Ende", """
Zuerst hält an, wer Daten erzeugt, danach, wer sie verbraucht. Andersherum schriebe der Callback in einen Ring, den niemand mehr leert.

*Handbuch: Kapitel 6, Abschnitt „Anfang und Ende“.*
"""),
    step("include/fec.h", "// Losses, over Wi-Fi above all, come in bursts.", "5 · Parität: Verluste ersetzen, ohne zu fragen", """
*Antwort zu 4:* Der Callback hat eine harte Frist, der Sendethread nur eine weiche. Deshalb tut der Callback so wenig wie möglich. Das Paket selbst verzögert die Parität nicht, denn sie wird erst nach dem Senden berechnet.

---

**Worauf achten**
- Parität ist das bitweise XOR von vier Paketen. Fehlt eines davon, ergibt es sich aus den drei anderen und der Parität.
- Die vier sind keine Nachbarn. Zwei Gruppen laufen verschränkt, jede nimmt jedes zweite Paket. Gehen zwei Pakete hintereinander verloren, fehlt jeder Gruppe nur eines, und beide lassen sich ersetzen.
- Die Parität einer Gruppe geht erst hinaus, wenn das erste Paket der nächsten unterwegs ist. Sonst könnte derselbe Ausfall ein Paket und die Parität seiner eigenen Gruppe treffen.

**Ausprobieren:** Mit einer Latenz von 50 ms warnt der Sender, dass eine Reparatur 40 ms braucht, mehr als die Hälfte davon. Strg+C beendet ihn. `--silentAudio` ersetzt die Soundkarte durch eine Attrappe:

>> ./build/build/Release/sender/vergil-sender --silentAudio --latency 50

**Frage:** Vier Pakete je Gruppe, Abstand zwei: Wie viel zusätzlicher Verkehr ist das, und wie lange kann eine Reparatur dauern?

*Handbuch: Kapitel 6, Abschnitt „Verschränkte Parität“; Kapitel 4, Abschnitt „Paritätspakete“.*
"""),
    step("streaming/fec.cpp", "FecEncoder::add(", "5b · So sammelt der Sender die Parität", """
Der Sendethread reicht jedes Paket herein. Meist kommt nichts zurück, nach dem ersten Paket einer neuen Runde die fertige Parität der vorigen.

Auch die Zeitstempel werden verknüpft (`lane.t ^= header->t`). Ein ersetztes Paket hat damit wieder seinen genauen Zeitpunkt.
"""),

    # ------------------------------------------------------------------------ Etappe II
    step("receiver/receiver.cpp", "while (!loop.shuttingDown()) {", "6 · Die Phasen eines Empfängers", """
*Antwort zu 5:* Ein Paritätspaket auf vier Pakete sind 25 % mehr. Die Parität folgt höchstens 4 × 2 = 8 Pakete nach dem verlorenen, also nach bis zu 40 ms. So viel Zeit muss die Latenz lassen.

---

**Etappe II: Aus dem Netz in den Ring.** Aus dem Netz kommen Pakete doppelt, vertauscht, verspätet oder gar nicht. Am Ende dieser Etappe liegt daraus eine lückenlose Folge von Frames im Ring, und zu jeder Stelle ist bekannt, wann sie zu hören sein soll.

**Worauf achten**
- Ein Empfänger durchläuft Phasen: Sender suchen, auf ein erstes Paket warten, spielen. Endet eine, beginnt die Schleife von vorn. Deshalb ist es egal, in welcher Reihenfolge man die Geräte einschaltet.
- Die Soundkarte wird erst in `PlaybackSession` geöffnet. Da ist das Format schon aus einem echten Paket bekannt.
- Zu jeder Wiedergabe gehört ein eigenes Objekt. Wechselt das Format, wird nichts umgebaut, sondern abgebaut und neu angelegt.

**Frage:** Was außer einem Signal beendet eine laufende Wiedergabe, und wer bemerkt es? Suche in `playback_session.cpp`.

*Handbuch: Kapitel 3 „Architektur“, Abschnitt „Die Phasen eines Empfängers“.*
"""),
    step("include/control_loop.h", "bool run() {", "6b · Eine Schleife für alle Phasen", """
Jede Phase läuft in derselben Ereignisschleife, bis ein Handler `endPhase()` ruft.

`run()` liefert `false`, wenn ein Signal kam, und jeder weitere Aufruf kehrt dann sofort zurück. So braucht keine Phase eine eigene Behandlung von Strg+C.

*Handbuch: Kapitel 3, Abschnitt „Die Schleife des Hauptthreads“.*
"""),
    step("streaming/stream_assembler.cpp", "void StreamAssembler::onDatagram(", "7 · Prüfen und einordnen", """
*Antwort zu 6:* Fünf Sekunden ohne ein Paket (`StreamEnded`) oder ein anderes Tonformat (`FormatChanged`). Beides bemerkt `PlaybackSession::watch`, einmal je Sekunde auf dem Hauptthread. Es bekommt dafür eine Momentaufnahme vom Empfangsthread.

---

**Worauf achten**
- Erst prüfen, dann benutzen. Zu kurze Pakete, fremde Köpfe und ein zweiter Sender in derselben Gruppe werden gezählt und verworfen.
- Hier gibt es weder Socket noch Uhr. Die Ankunftszeit kommt als Argument herein. Darum lässt sich jeder Fall im Test nachstellen (Station 26).

**Frage:** Bei 200 Paketen in der Sekunde läuft die Paketnummer nach 248 Tagen über. Was passiert dann?

*Handbuch: Kapitel 7 „Empfang und Fehlerkorrektur“, Abschnitt „Erst prüfen, dann einordnen“.*
"""),
    step("streaming/stream_assembler.cpp", "const std::int32_t ahead = distance(header->seq, expected_);", "7b · Der Abstand entscheidet", """
**Worauf achten**
- `distance` (am Anfang der Datei) rechnet **mit Vorzeichen**. Früher war der Abstand vorzeichenlos. Ein vertauschtes Paket sah dann aus wie eine Lücke von vier Milliarden Paketen und warf den Empfänger aus dem Takt.
- Ein Paket landet erst im Fenster (`hold`) und kommt danach in den Ring (`release`). Dazwischen darf es warten, bis seine Vorgänger da sind.

**Ausprobieren:** Der Test `swapped packets are put back in order` schickt die Pakete 0, 2, 1, 3. Gehe den Code dafür von Hand durch: Welchen Wert hat `ahead` jedes Mal? (Der Reihe nach 0, 1, 0, 0.)

*Handbuch: Kapitel 7, Abschnitt „Ein Fehler, der lange unbemerkt blieb“.*
"""),
    step("streaming/stream_assembler.cpp", "void StreamAssembler::release(", "8 · Warten oder aufgeben", """
*Antwort zu 7:* Nichts. Auf 4.294.967.295 folgt die 0, und die Differenz der beiden ist, als Zahl mit Vorzeichen gelesen, genau 1. Der Test `sequence numbers may wrap` prüft das.

---

Was der Reihe nach da ist, geht sofort in den Ring. Gewartet wird nur hinter einer Lücke. Wie lange, entscheidet `outOfPatience` (nächster Schritt).

**Frage:** Das übernächste Paket liegt schon im Speicher, trotzdem wartet der Empfänger. Warum spielt er es nicht einfach?

*Handbuch: Kapitel 7, Abschnitt „Warten oder aufgeben“.*
"""),
    step("streaming/stream_assembler.cpp", "bool StreamAssembler::outOfPatience(", "8b · Wann die Geduld endet", """
**Worauf achten**
- Aufgegeben wird erst, wenn **beides** zutrifft: Genug Pakete haben das fehlende überholt, und seit dem nächsten sind 20 ms vergangen. Die Zahl allein täuscht, denn nach einer Pause im Netz kommen zehn Pakete auf einmal.
- Droht der Ring leerzulaufen, wird nicht mehr gewartet. Eine kurze Stille an der richtigen Stelle ist besser als ein leerer Ring, nach dem sich die Wiedergabe neu ausrichten muss.
- `patience_` ist ohne Parität vier Pakete. Enthält der Strom Paritätspakete, wächst es auf die Dauer einer Reparatur, in der Voreinstellung zehn.

**Ausprobieren:** Ersetze die letzte Zeile durch `return true;`. Dieser Test scheitert dann: Ein Schub von Paketen lässt das fehlende sofort als verloren gelten.

""" + run("a burst does not exhaust the patience") + """
"""),
    step("streaming/stream_assembler.cpp", "void StreamAssembler::repair(Parity& parity", "9 · Reparieren", """
*Antwort zu 8:* Ein Ring kennt keine Lücken. Ohne das fehlende Paket stünde alles dahinter 5 ms zu früh. An diese Stelle gehört also entweder das Paket oder gleich viel Stille, und die lässt sich nicht mehr ersetzen. Solange Zeit ist, lohnt sich das Warten.

---

**Worauf achten**
- Zuerst zählt die Funktion, wie viele Pakete der Gruppe fehlen. Repariert wird nur, wenn es genau eines ist.
- Fehlen zwei, bleibt die Parität liegen. Kommt eines der beiden verspätet an, reicht sie für das andere.
- Das ersetzte Paket nimmt denselben Weg wie ein empfangenes: `hold`, dann `release`. Dahinter gibt es keinen Sonderfall mehr.
- Zum Rechnen müssen auch die Pakete der Gruppe noch da sein, die längst im Ring liegen. Das Fenster merkt sich deshalb 64 Pakete, und eine Gruppe darf sich über höchstens 48 erstrecken.

**Ausprobieren:** Lösche die Zeile `t ^= slot(seq).t;`. Der Ton stimmt noch, aber der Zeitpunkt nicht, und dieser Test scheitert:

""" + run("any single loss is repaired, stamp included") + """

**Frage:** Ein Paket wurde aus der Parität ersetzt, und kurz danach kommt das Original doch noch an. Was geschieht?

*Handbuch: Kapitel 7, Abschnitt „Reparieren“.*
"""),
    step("streaming/stream_assembler.cpp", "void StreamAssembler::deliver(", "10 · In den Ring", """
*Antwort zu 9:* Es wird als Duplikat gezählt und verworfen. `hold` hat das ersetzte Paket unter derselben Nummer eingetragen, also liefert `has()` für das Original `true`.

---

**Worauf achten**
- Zwei Dinge gehen an den Audiothread: die Frames und ein kurzer Bericht „Position `first` ist zum Zeitpunkt `t` fällig“. Beide nehmen einen Ring ohne Lock.
- `writePosition()` zählt alle Frames seit dem Anfang. Nur deshalb benennt ein Bericht eine Stelle eindeutig.
- Passt ein Paket nicht in den Ring, kündigt `restartPending_` dem Audiothread eine neue Zeitachse an. Der wirft dann weg, was von der alten noch im Ring liegt.

**Frage:** Für ein verlorenes Paket schreibt `conceal` (nächster Schritt) Stille in den Ring. Warum bekommt sie keinen eigenen Bericht?

*Handbuch: Kapitel 7, Abschnitt „In den Ring“.*
"""),
    step("streaming/stream_assembler.cpp", "void StreamAssembler::conceal()", "10b · Stille statt Lücke", """
Für ein verlorenes Paket kommt genauso viel Stille in den Ring. Alle späteren Frames behalten dadurch ihre Position, und die Zeitachse läuft ungestört weiter.

**Ausprobieren:** Ersetze die Bedingung mit `writeSilence` durch `if (false)`. Dann wird keine Stille mehr geschrieben, und dieser Test scheitert:

""" + run("a missing packet becomes silence once patience runs out") + """

*Handbuch: Kapitel 7, Abschnitt „Warum Lücken gefüllt werden müssen“.*
"""),

    # ----------------------------------------------------------------------- Etappe III
    step("clocksync/clock_sync.cpp", "const auto t4 = std::chrono::nanoseconds{", "11 · Vier Zeitstempel", """
*Antwort zu 10:* Sie braucht keinen. Die Zeitachse zieht zwischen zwei Berichten eine Gerade. Die Pakete vor und nach der Lücke liegen dank der Stille genau so viele Frames auseinander, wie ihre Zeitpunkte es verlangen.

---

**Etappe III: Zur richtigen Zeit.** Der Ton liegt bereit. Jetzt muss jeder Frame den Lautsprecher zu seinem Zeitpunkt verlassen. Dafür braucht der Empfänger die Uhr des Senders, eine Zeitachse und einen Regelkreis.

Der Master schickt `Sync` um t1, sie kommt um t2 an. Der Slave schickt `DelayReq` um t3, sie kommt um t4 an, und `DelayResp` bringt t4 zurück. t1 und t4 liest der Master von seiner Uhr ab, t2 und t3 der Slave von seiner.

**Worauf achten**
- `a` ist der Hinweg plus der Abstand der Uhren, `b` der Rückweg minus diesen Abstand. Die halbe Differenz ist der Abstand, die halbe Summe die Laufzeit.
- Das stimmt nur, wenn beide Wege gleich lange dauern. Der halbe Unterschied steckt als Fehler im Ergebnis, und mit diesen vier Zahlen lässt er sich nicht erkennen.
- Eine Antwort zählt nur, wenn sie zur letzten eigenen Frage gehört und die letzte Sync-Nachricht noch frisch ist.
- Die einzelne Messung wird nie direkt benutzt. Sie geht in den Servo.

**Frage:** Der Master liest t1 = 100,0 ms und t4 = 110,3 ms ab, der Slave t2 = 105,2 ms und t3 = 115,1 ms. Wie weit geht der Slave vor, und wie lange dauert ein Weg?

*Handbuch: Kapitel 5 „Uhrenabgleich“, Abschnitt „Vier Zeitstempel“.*
"""),
    step("clocksync/servo.cpp", "void Servo::addSample(", "12 · Der Servo", """
*Antwort zu 11:* a = 5,2 ms und b = −4,8 ms. Der Slave geht (5,2 + 4,8) / 2 = 5,0 ms vor, und ein Weg dauert (5,2 − 4,8) / 2 = 0,2 ms.

---

**Worauf achten**
- **Start:** Von acht Messungen gewinnt die mit der kürzesten Laufzeit. Störungen verlängern einen Weg, sie verkürzen ihn nie. Die schnellste Messung ist also die am wenigsten gestörte.
- **Sieb:** Jede Richtung hat ihre eigene Schwelle. Am schädlichsten ist eine Messung, bei der nur ein Weg gestört war, und im Mittel beider Wege fiele sie kaum auf.
- **Zweifel:** Dauerte eine Messung länger als die schnellste im Fenster, kann ihr Offset um genau so viel falsch sein (`doubt`). Vom Fehler zählt nur, was darüber hinausgeht.
- **Regelung:** Die Abbildung ist ein Punkt mit einer Steigung (`skew`). Jede Messung verschiebt beides ein wenig, am Anfang mit großen Schritten, später mit kleinen.
- **Sprung:** Fünf Fehler über 1 ms hintereinander, die keine Laufzeit erklärt, sind kein Rauschen. Dann beginnt der Servo von vorn.

**Ausprobieren:** Drehe den Vergleich in `std::min_element` um (`x.delay > y.delay`). Dieser Test scheitert dann:

""" + run("the servo seeds from eight samples and picks the lowest delay") + """

**Frage:** Warum gehen auch abgelehnte Messungen in das Fenster ein, aus dem die Schwelle berechnet wird?

*Handbuch: Kapitel 5, Abschnitte „Der Servo“ und „Zustände“.*
"""),
    step("clocksync/clock_sync.cpp", "void ClockSync::updateMapping(", "13 · Der Seqlock: schreiben", """
*Antwort zu 12:* Wird das Netz dauerhaft langsamer, müssen die Schwellen mitwachsen. Gingen nur angenommene Messungen ein, bliebe die Schwelle, wo sie war. Das Sieb würde dann alles ablehnen und nie wieder etwas durchlassen.

---

Der Uhrenthread gibt vier Werte an den Audiothread weiter.

**Worauf achten**
- Die vier Werte gehören zusammen. Mit einem alten und drei neuen spielte der Empfänger für einen Moment zur falschen Zeit.
- Der Schreiber macht den Zähler vorher ungerade und nachher wieder gerade.
- Auch die vier Werte sind Atomics, mit `relaxed`. Sonst wäre das gleichzeitige Lesen und Schreiben in C++ ein Data Race, selbst wenn der Leser das Ergebnis verwirft.

**Frage:** Warum kein `std::mutex`? Der Audiothread hielte ihn doch nur, um vier Zahlen zu lesen.

*Handbuch: Kapitel 9 „Nebenläufigkeit“, Abschnitt „Der Seqlock“; Kapitel 5, Abschnitt „Weitergabe an den Audiothread“.*
"""),
    step("clocksync/clock_sync.cpp", "std::optional<ClockMapping> ClockSync::mapping() const noexcept {", "13b · Der Seqlock: lesen", """
Der Leser liest den Zähler zweimal. War er ungerade oder hat er sich geändert, gilt das Gelesene nicht.

Niemand wartet: Der Schreiber kommt immer durch, der Leser versucht es höchstens viermal. `Playback` benutzt sonst einfach die vorige Abbildung.
"""),
    step("include/presentation_timeline.h", "framesAhead(double m", "14 · Die Zeitachse", """
*Antwort zu 13:* Gefährlich ist nicht die eigene Dauer, sondern die des anderen. Unterbricht das Betriebssystem den Uhrenthread, während er den Mutex hält, wartet der Audiothread, bis dieser unwichtigere Thread wieder an der Reihe ist. Das kann viele Millisekunden dauern, und dann ist die Frist des Callbacks vorbei.

---

Hier kommen die Berichte aus Station 10 an.

**Worauf achten**
- Die Frage lautet: Welche Stelle im Ring ist zur Masterzeit `m` fällig? Die Antwort ist ihr Abstand zur Leseposition `k`, in Frames und mit Nachkommastellen.
- Berichte kommen fast eine Latenz im Voraus, also bis zu 100 ms vor ihrem Zeitpunkt. Gesucht ist das Paar, das `m` einschließt. Dazwischen wird geradlinig gerechnet.
- Man könnte auch aus den beiden neuesten Berichten zurückrechnen. Deren Zittern würde dabei bis zu zwanzigfach verstärkt: 100 ms Entfernung bei 5 ms Abstand.
- Positionen werden als ganze Zahlen voneinander abgezogen und erst danach umgewandelt. So bleibt die Rechnung genau, egal wie lange der Strom schon läuft.

**Ausprobieren:** Ersetze die Bedingung der Schleife durch `false`. Dann gelten immer die beiden ältesten Berichte, und dieser Test scheitert:

""" + run("interpolates between the reports around the time asked about") + """

**Frage:** Der Sender verstummt mitten im Strom. Was liefert `framesAhead` danach, und was folgt daraus?

*Handbuch: Kapitel 8 „Wiedergabe“, Abschnitt „Die Zeitachse“.*
"""),
    step("receiver/playback.cpp", "void Playback::play(", "15 · Der Callback der Wiedergabe", """
*Antwort zu 14:* Es rechnet aus den beiden letzten Berichten weiter. Fällig ist dann ein Frame, den es im Ring noch gar nicht gibt. Der Ring läuft leer, `play` beginnt von vorn, und der Regelkreis wartet still, bis wieder Pakete da sind.

---

**Worauf achten**
- Der Ablauf ist immer gleich: Fehler messen (`timingError`), Regelkreis fragen (`loop_.update`), umrechnen (`resampler_.process`), Lautstärke (`gain_.apply`).
- Ohne Uhr kein Ton. Solange keine Abbildung da ist, hält der Empfänger nur die neuesten Frames bereit und spielt Stille.
- Beginnt eine neue Zeitachse (`restart`), wirft `skipTo` weg, was von der alten noch im Ring liegt. Für diese Frames gibt es keinen Zeitpunkt mehr.
- Der Resampler liest direkt aus dem Ring. Erst `commitRead` gibt den Platz für den Empfangsthread frei.

**Frage:** Warum zählt `timingError` (nächster Schritt) am Ende noch `resampler_.inputDistance()` dazu?

*Handbuch: Kapitel 8, Abschnitt „Wenn etwas schiefgeht“.*
"""),
    step("receiver/playback.cpp", "std::optional<double> Playback::timingError(", "15b · Die Frage bei jedem Callback", """
Drei Zeilen tragen alles: Wann ist dieser Callback zu **hören** (`heardLocal_`)? Welche Masterzeit ist das (`heardMaster_`)? Welcher Frame wäre dann dran (`framesAhead`)?

Die Ausgabelatenz gehört dazu. Vom Callback bis zum Schall vergeht bei jedem Gerät eine andere Zeit, und nur wer sie kennt, trifft den Zeitpunkt. Station 20 misst sie.

*Handbuch: Kapitel 8, Abschnitt „Die Frage bei jedem Callback“.*
"""),
    step("include/rate_loop.h", "[[nodiscard]] Step update(double tD", "16 · Der Regelkreis", """
*Antwort zu 15:* Der Resampler hat schon Frames gelesen, die noch nicht erklungen sind: Für jeden Ausgabewert braucht er auch die rund 32 Frames dahinter. Die Leseposition ist dem Ton also voraus, und `inputDistance` sagt, um wie viel. Ohne diesen Anteil läge der Empfänger etwa 0,7 ms daneben.

---

**Worauf achten**
- Drei Phasen: `Waiting` (still, bis der fällige Frame da ist), `Settling` (vier Sekunden lang schnell regeln), `Running` (ruhig regeln).
- Zum Start wird geschnitten, nicht geregelt. Frames, deren Zeitpunkt vorbei ist, fallen weg. Übrig bleibt ein Fehler von weniger als einem Frame.
- Über 5 ms Fehler beginnt der Kreis von vorn. Mit höchstens 0,5 % Korrektur bräuchte er dafür mindestens eine Sekunde.
- `integral_` lernt, um wie viel die Soundkarten von Sender und Empfänger verschieden schnell laufen. Ist der Kreis eingeschwungen, kommt fast die ganze Korrektur von dort.

**Ausprobieren:** Setze in `setBandwidth` am Ende `ki_ = 0.0;`. Zwei Tests scheitern, darunter die Simulation des geschlossenen Kreises: Ohne den integralen Anteil bleibt immer ein Rest.

""" + run("[rate_loop]") + """

**Frage:** Warum behält `restart()` den gelernten Wert `integral_`, während `configure()` ihn löscht?

*Handbuch: Kapitel 8, Abschnitt „Der Regelkreis“; Kapitel 2, Abschnitt „Regelkreise“.*
"""),
    step("include/resampler.h", "void compute(std::int16_t* out) const noexcept {", "17 · Der Resampler", """
*Antwort zu 16:* Nach `restart()` sind es noch dieselben beiden Soundkarten. Ihr Unterschied gilt weiter, und der Kreis schwingt schneller ein. `configure()` leitet eine neue Wiedergabe ein, vielleicht mit einem anderen Sender. Da wäre der alte Wert falsch.

---

**Worauf achten**
- Jeder Ausgabewert ist eine gewichtete Summe aus 64 Eingabewerten. Die Gewichte hängen davon ab, wo der Ausgabewert zwischen zwei Eingabewerten liegt (`frac_`).
- Die Gewichte stehen in einer Tabelle für 256 Zwischenstellen. Dazwischen wird linear gemischt. Sinus und Fensterfunktion rechnet niemand im Audiothread aus.
- Das Verhältnis darf sich bei jedem Callback ändern. Es bestimmt nur, wie weit `frac_` nach jedem Ausgabewert weiterrückt.
- Am Ende wird begrenzt (`clamp`). Eine Summe knapp über dem Höchstwert liefe sonst ins Negative über, und das knackt laut.

**Ausprobieren:** Lass in `inputDistance` das `- frac_` weg. Im Betrieb sähe der Regelkreis dann einen Sägezahn, der nicht da ist, und dieser Test scheitert:

""" + run("input distance tracks the output position exactly") + """

**Frage:** Statt 64 Werten könnte man nur die beiden Nachbarn nehmen und linear dazwischen rechnen. Was klänge schlechter?

*Handbuch: Kapitel 8, Abschnitt „Der Resampler“; Kapitel 2, Abschnitt „Resampling“.*
"""),

    # ------------------------------------------------------------------------ Etappe IV
    step("receiver/receiver_agent.cpp", "void ReceiverAgent::onMessage(", "18 · Sender finden", """
*Antwort zu 17:* Hohe Töne würden leiser, und es kämen Töne hinzu, die in der Aufnahme nicht vorkommen. Wie stark, hängt von `frac_` ab, und das wandert langsam. Man hörte also eine Klangfarbe, die sich ständig ändert.

---

**Etappe IV: Finden, bedienen, einmessen.** Die Kette spielt. Jetzt geht es darum, wie Sender und Empfänger zueinander finden, wie man sie von einem anderen Rechner aus bedient und wie man die eine Zahl misst, die Vergil nicht selbst wissen kann.

**Worauf achten**
- Sender und Empfänger melden sich jede Sekunde in einer gemeinsamen Multicast-Gruppe. Es gibt keinen zentralen Dienst und keine Adressen, die man eintragen müsste.
- Aus der Meldung kommen Name und Gruppen des Senders. `from` ist die Schnittstelle, über die sie ankam. Damit steht fest, auf welchem Weg der Sender erreichbar ist, auch wenn der Rechner in mehreren Netzen hängt.
- Das Suchen (`waitForSender`, weiter oben) ist eine Phase wie in Station 6: Die Schleife läuft, bis dieser Handler `endPhase()` ruft.
- Nach einem Befehl meldet sich der Empfänger sofort, auch wenn sich nichts geändert hat. Diese Meldung ist die Quittung.

**Ausprobieren:** Starte einen Empfänger, der eine Attrappe als Soundkarte benutzt:

>> ./build/build/Release/receiver/vergil-receiver --silentAudio --name test

In einem zweiten Terminal zeigt `./build/build/Release/ctl/vergil-ctl list` ihn mit „waiting for a stream“.

**Frage:** Zwei Empfänger heißen beide `kueche`. Was bewirkt `vergil-ctl volume kueche 40`, und was zeigt `vergil-ctl list`?

*Handbuch: Kapitel 10 „Suche und Steuerung“, Abschnitte „Alle sagen, wer sie sind“ und „Eine Schnittstelle, ein Socket“.*
"""),
    step("control/control_client.cpp", "ControlClient::setLevel(", "19 · Lautstärke: ein Befehl ohne Verbindung", """
*Antwort zu 18:* Beide stellen ihre Lautstärke um, denn der Befehl geht an einen Namen und nicht an eine Adresse. `vergil-ctl list` zeigt aber nur einen Eintrag, weil es sich die Geräte nach Namen merkt. Namen sollten deshalb eindeutig sein.

---

**Worauf achten**
- Der Befehl wird alle 200 ms wiederholt, bis die Meldung des Empfängers den neuen Wert zeigt. Nach 2,5 Sekunden gilt das Gerät als nicht erreichbar.
- Der Befehl nennt das Ziel („40“) und nicht die Änderung („10 leiser“). Nur deshalb darf man ihn beliebig oft wiederholen.
- Frühere Meldungen werden zuerst gelöscht. Sonst könnte eine alte den Wert bestätigen, obwohl das Gerät längst aus ist.

**Frage:** Der Befehl kommt an, aber die Meldung des Empfängers geht im WLAN verloren. Was geschieht?

*Handbuch: Kapitel 10, Abschnitt „Lautstärke stellen“.*
"""),
    step("include/gain.h", "void apply(std::int16_t* samples", "19b · Die Lautstärke im Audiothread", """
Im Audiothread kommt nur eine einzige atomare Zahl an. `apply` nähert sich ihr allmählich, in höchstens 20 ms, weil ein Sprung knacken würde.

**Ausprobieren:** Ersetze in `updateTarget` `x * x * x` durch `x`. Dieser Test scheitert dann. Warum die dritte Potenz? Der Kommentar über der Klasse erklärt es.

""" + run("half the volume is an eighth of the amplitude") + """

*Handbuch: Kapitel 8, Abschnitt „Lautstärke“.*
"""),
    step("calibrate/calibrate.cpp", "Result measure(Setup& setup", "20 · Einmessen", """
*Antwort zu 19:* Nach 200 ms schickt `vergil-ctl` denselben Befehl noch einmal. Der Empfänger stellt denselben Wert noch einmal ein, hörbar ändert sich nichts, und er meldet sich erneut. Genau dafür meldet er sich auch dann, wenn nichts zu ändern war.

---

**Worauf achten**
- Der Sender schickt mit `--testSignal` zu Beginn jeder Sekunde einen kurzen Rauschimpuls. Aus dem Paket geht hervor, wann er zu hören sein soll, aus der Aufnahme, wann er zu hören war.
- `vergil-calibrate` nimmt dafür selbst am Uhrenabgleich teil und liest den Strom mit. Es fragt den Empfänger nicht nach seiner Meinung, sondern hört hin.
- `OnlyThisOne` schaltet alle anderen Räume stumm und im Destruktor wieder ein. Das klappt auch nach einem Fehler oder nach Strg+C.

**Frage:** Eingestellt ist `outputLatency = 10`. Der Impuls kommt 25 ms zu spät an, das Mikrofon braucht 5 ms und steht einen Meter entfernt. Welcher Wert ist richtig?

*Handbuch: Kapitel 11 „Kalibrierung“, Abschnitt „So wird gemessen“.*
"""),
    step("calibrate/calibrate.cpp", "result.suggested = ", "20b · Der Vorschlag", """
Der Vorschlag ist die bisherige Einstellung plus die gemessene Verspätung, abzüglich Mikrofonlatenz und Schallweg.

Gerechnet wird mit dem Median. Ein einzelner Ausreißer ändert daran fast nichts.

*Handbuch: Kapitel 11, Abschnitt „Was das Mikrofon selbst hinzufügt“.*
"""),
    step("calibrate/latency_analysis.cpp", "std::optional<BurstMatch> findBurst(", "21 · Den Impuls finden", """
*Antwort zu 20:* 10 + 25 − 5 − 2,9 = 27,1 ms. Der Schall braucht für einen Meter bei 343 m/s rund 2,9 ms. Diese Zeit gehört wie die des Mikrofons zur Messung und nicht zum Lautsprecher.

---

**Worauf achten**
- Gesucht wird mit **Korrelation**: Das bekannte Muster wandert über die Aufnahme. Wo es passt, wird die Summe groß, während sich anderes Geräusch herausmittelt.
- Der höchste Wert liegt fast nie genau auf einem Abtastwert. Eine Parabel durch die drei höchsten liefert den Rest, genauer als ein Abtastwert.
- Verglichen werden Beträge, denn manche Mikrofone und Verstärker drehen das Signal um.
- `clarity` sagt, wie weit die Spitze den Durchschnitt überragt. Reicht das nicht, heißt die Antwort „nichts gefunden“ und nicht irgendeine Zahl.

**Ausprobieren:** Vergleiche in `louder` ohne `std::abs`. Dieser Test scheitert dann:

""" + run("a quiet, inverted burst in noise is still found") + """

**Frage:** `measure` sucht jeden Impuls nur in einem Fenster von 100 ms vor bis 500 ms nach seinem Zeitpunkt. Warum nicht in der ganzen Aufnahme?

*Handbuch: Kapitel 11, Abschnitte „Wann war der Impuls zu hören?“ und „Wenn die Messung unruhig ist“.*
"""),

    # ------------------------------------------------------------------------- Etappe V
    step("receiver/receiver.cpp", 'app.set_config("--config"', "22 · Eine Einstellung, zwei Wege", """
*Antwort zu 21:* Der Impuls kommt jede Sekunde wieder und klingt immer gleich. In der ganzen Aufnahme gäbe es viele gleich gute Treffer. Das Fenster ist kürzer als eine Sekunde und enthält nur den, der zu diesem Zeitpunkt gehört.

---

**Etappe V: Konfiguration und Betrieb.** Aus dem Programm wird ein Gerät, das nach dem Einschalten von selbst spielt. Dazu gehören eine Datei mit Einstellungen, ein Dienst und eine Installation, die nichts kaputt macht.

Diese beiden Zeilen machen aus allen Optionen auch Einträge einer Datei.

**Worauf achten**
- Jede lange Option gibt es auch in der Datei, ohne die beiden Striche. Es gibt keine zweite Liste zu pflegen, und die Prüfung gilt für beide Wege: `outputLatency = -5` wird abgelehnt.
- Die Kommandozeile gewinnt gegen die Datei. So probiert man einen Wert aus, ohne die Datei anzufassen.
- Ein unbekannter Name ist ein **Fehler**. Mit `outputLatenci = 12` würde der Empfänger sonst ohne ein Wort starten, und der Raum käme weiter zu spät.

**Ausprobieren:** Schreibe `outputLatenci = 12` in eine Datei `test.toml` und starte `vergil-receiver --config test.toml`. Das Programm endet mit „INI was not able to parse outputLatenci“.

**Frage:** In `sender.toml` steht `latency = 100`, gestartet wird mit `--config sender.toml --latency 50`. Was gilt, und warum erscheint eine Warnung?

*Handbuch: Kapitel 12 „Betrieb und Konfiguration“, Abschnitt „Die Konfigurationsdateien“.*
"""),
    step("packaging/config/receiver.toml", "outputLatency = 0", "22b · Die Datei, die mit installiert wird", """
Aktive Zeilen zeigen die Voreinstellungen, auskommentierte, was sonst noch möglich ist. Die Datei ist zugleich ihre Anleitung.

`outputLatency` ist die Zahl, die `vergil-calibrate` in Station 20 vorschlägt. Sie ist in jedem Raum eine andere.
"""),
    step("conanfile.txt", "[requires]", "23 · Abhängigkeiten und Build", """
*Antwort zu 22:* 50 ms, denn die Kommandozeile gewinnt. Die Warnung kommt vom Sender: Mit der eingestellten Parität kann eine Reparatur 40 ms dauern, und das ist mehr als die Hälfte der Latenz.

---

**Worauf achten**
- Vier fremde Bibliotheken mit festen Versionen. Conan lädt oder baut sie und schreibt die Dateien, mit denen CMake sie findet, dazu das Preset `conan-release`.
- Was sich ohne Soundkarte und Netz prüfen lässt, steckt nicht in den Programmen, sondern in Bibliotheken wie `streaming`, `clocksync` und `control` oder in Headern. Dieselben Teile bindet `vergil_tests` ein.

**Frage:** Warum stehen hier feste Versionen und keine Bereiche wie „3.x“?

*Handbuch: Kapitel 13 „Build, Tests und Messungen“, Abschnitt „Der Build“; Kapitel 3, Abschnitt „Bibliotheken“.*
"""),
    step("CMakeLists.txt", "option(VERGIL_WARNINGS_AS_ERRORS", "23b · Die Schalter des Builds", """
Drei Schalter, alle aus. `VERGIL_NATIVE_ARCH` ist nur richtig, wenn das Programm auf derselben Art Rechner läuft, auf der es gebaut wird.

Die Ziele heißen `sender` und `receiver`, die Programme `vergil-sender` und `vergil-receiver`. In `/usr/local/bin` wäre `receiver` zu allgemein. Den Namen setzt `receiver/CMakeLists.txt`.
"""),
    step("CMakeLists.txt", "foreach(service sender receiver)", "24 · Installieren, ohne etwas zu überschreiben", """
*Antwort zu 23:* Damit der Build heute und in einem Jahr dasselbe ergibt, auf dem eigenen Rechner wie in der CI. Eine neue Version kommt dann bewusst dazu, als eigene Änderung in der Historie, und wenn danach etwas nicht mehr geht, sieht man, woran es liegt.

---

**Worauf achten**
- Die Programme kommen auf jedem System nach `bin`. Dienste und Einstellungen gibt es nur unter Linux dazu.
- `configure_file` ersetzt die Platzhalter `@…@` in der Vorlage. So steht im Dienst der Pfad, unter dem das Programm wirklich liegt.
- Eine Einstellungsdatei wird nur angelegt, wenn noch keine da ist. Ein einfaches `install(FILES …)` würde bei jedem Update die gemessene Latenz mit einer Null überschreiben.
- `DESTDIR` steht nur in der Prüfung. `file(INSTALL …)` setzt es selbst davor.

**Ausprobieren:** Führe unter Linux zweimal `DESTDIR=/tmp/probe cmake --install build/build/Release` aus. Beim zweiten Mal steht dort „Keeping: /tmp/probe/etc/vergil/receiver.toml“, und das eigene System bleibt unberührt.

**Frage:** Eine neue Version kennt eine Einstellung mehr, eine andere ist weggefallen. Was merkt jemand, dessen alte Datei erhalten blieb?

*Handbuch: Kapitel 12, Abschnitt „Bauen und installieren“.*
"""),
    step("packaging/systemd/vergil-receiver.service.in", "[Service]", "25 · Der Dienst", """
*Antwort zu 24:* Von der neuen Einstellung nichts: Sie hat ihre Voreinstellung, bis man sie einträgt. Steht dagegen die weggefallene noch in der Datei, startet der Dienst nicht mehr, weil unbekannte Namen ein Fehler sind. Die Meldung im Journal nennt den Namen.

---

**Worauf achten**
- `Restart=always` gehört zum Entwurf. Fehlt beim Start die Soundkarte, beendet sich der Empfänger mit einer klaren Meldung, und systemd versucht es alle drei Sekunden wieder.
- `DynamicUser` legt für die Laufzeit einen eigenen Benutzer an, ohne Passwort und ohne Heimverzeichnis. An die Soundkarte kommt er über die Gruppe `audio`.
- `LimitRTPRIO` erlaubt Echtzeitpriorität ohne root. Fehlt das Recht, läuft der Empfänger trotzdem und meldet, dass er mit normaler Priorität auskommen muss.
- Der Rest nimmt dem Dienst weg, was er nicht braucht: Schreibrechte am System, Heimverzeichnisse, Kernel-Einstellungen, andere Arten von Sockets.

**Ausprobieren:** Nach der Installation prüft `systemd-analyze verify /etc/systemd/system/vergil-receiver.service` die Datei, ohne den Dienst zu starten.

**Frage:** Ohne Soundkarte beendet sich der Empfänger, ohne Sender sucht er beliebig lange weiter. Warum dieser Unterschied?

*Handbuch: Kapitel 12, Abschnitte „Als Dienst“ und „Einen Raum einrichten“.*
"""),

    # ------------------------------------------------------------------------ Etappe VI
    step("tests/test_stream_assembler.cpp", "struct Rig {", "26 · Ein Test ohne Netz und ohne Uhr", """
*Antwort zu 25:* Ein fehlender Sender ist der Normalfall, denn er wird vielleicht erst abends eingeschaltet. Eine fehlende Soundkarte ist meist ein Fehler, etwa ein falscher Name in der Datei, und den soll man sofort sehen. Das Wiederholen übernimmt systemd, das es ohnehin kann.

---

**Etappe VI: Woher wissen wir, dass es stimmt?** Synchronität hört man erst, wenn sie fehlt. Die letzten drei Stationen zeigen, wie Vergil geprüft wird: jeder Teil für sich, alles zusammen, und auf jedem Betriebssystem.

**Worauf achten**
- Die Zeit ist eine Variable. `sendRaw` stellt sie um 5 ms weiter, ohne dass jemand wartet. So laufen alle Tests in wenigen Sekunden.
- Jedes Paket trägt seine Nummer als Ton. Am Inhalt des Rings sieht man deshalb, was wo gelandet ist.

**Frage:** Welche Art von Fehlern kann ein solcher Test grundsätzlich nicht finden?

*Handbuch: Kapitel 13, Abschnitt „Unit-Tests“.*
"""),
    step("tests/test_stream_assembler.cpp", 'TEST_CASE("a missing packet becomes silence once patience runs out"', "26b · Ein Verlust im Test", """
`rig.send({0, 2, 3, 4, 5})` ist der ganze Versuch: Paket 1 fehlt. Nach 15 ms wartet der Empfänger noch, nach 20 ms steht an seiner Stelle Stille (`-1`).

Geprüft wird auch die Zeitachse: Das Paket nach der Lücke steht genau zwei Pakete weit im Strom.

""" + run("a missing packet becomes silence once patience runs out") + """
"""),
    step("tools/smoke_test.py", "def true_errors(", "27 · Der Smoke-Test kennt die Wahrheit", """
*Antwort zu 26:* Alles, was erst zwischen den Teilen entsteht: Fehler zwischen Threads, falsche Einstellungen am Socket, das Zusammenspiel von Uhr, Regelkreis und Soundkarte. Dafür gibt es den ThreadSanitizer und den Smoke-Test.

---

Das Skript startet die echten Programme mit echten Sockets, jedes mit einer Attrappe als Soundkarte.

**Worauf achten**
- Sender und Empfänger laufen auf **einem** Rechner und haben dieselbe Uhr. Lokale Zeit und Masterzeit müssten also gleich sein. Jeder Unterschied ist ein Fehler des Uhrenabgleichs, und dazu kommt der Fehler des Regelkreises.
- Die Attrappen gehen mit Absicht falsch (`--silentAudioDrift`), die eine 60 ppm zu schnell, die andere 80 ppm zu langsam. Ohne Regelkreis liefen die Empfänger auseinander.
- Vor dem Start liest das Skript die Last des Rechners. Ist er ausgelastet, warnt es, denn dann sagen die Zeiten wenig.

**Ausprobieren:** Nach gut 15 Sekunden steht da, wie weit die Empfänger auseinanderliegen. Das geht nur auf einem ruhigen Rechner. Bei mehreren Netzen gehört noch `-n` mit dem Namen der Schnittstelle dazu.

>> cmake --build --preset conan-release && python3 tools/smoke_test.py --bin-dir build/build/Release

**Frage:** Ein Empfänger meldet in seinem Log einen Fehler von 3 µs, der Smoke-Test errechnet für ihn aber 80 µs. Wer hat recht?

*Handbuch: Kapitel 13, Abschnitte „Der Smoke-Test“ und „Messwerte“.*
"""),
    step(".github/workflows/ci.yml", "        include:", "28 · Drei Betriebssysteme", """
*Antwort zu 27:* Beide. Der Empfänger misst seinen Fehler an dem, was er für die Masterzeit hält. Liegt diese Vorstellung um 77 µs daneben, merkt er davon nichts. Der Smoke-Test sieht es, weil er beide Zeiten vergleichen kann.

---

**Worauf achten**
- Bei jedem Pull Request und jedem Push auf `main` macht die CI dasselbe wie man selbst: Conan, Preset, `ctest`. Was dort scheitert, lässt sich mit den Befehlen aus der `README.md` nachstellen.
- Unter Linux wird zusätzlich installiert, und systemd prüft beide Dienste. Das ist der Test für die **Konfiguration**.
- Ein eigener Lauf baut mit ThreadSanitizer. Er findet gleichzeitige Zugriffe auch dann, wenn ein Test trotz des Fehlers bestanden hätte.
- Der Smoke-Test fehlt mit Absicht. Auf geteilten Rechnern schwanken die Zeiten zu stark, und einen Test, der zufällig scheitert, beachtet bald niemand mehr.

**Frage:** Was wäre ohne die Zeile `fail-fast: false` anders?

*Handbuch: Kapitel 13, Abschnitt „CI“; Kapitel 15 „Grenzen und Ausblick“, Abschnitt „Was noch nicht erprobt ist“.*
"""),
    text_step("Prüfe dich selbst", """
*Antwort zu 28:* Scheitert ein System, bräche GitHub die beiden anderen Läufe ab. Man wüsste dann nicht, ob der Fehler überall auftritt oder nur dort.

---

# Prüfe dich selbst

Ohne Blick in den Code:

1. **Der Weg eines Frames:** Erkläre den Weg vom Mikrofon zum Lautsprecher. Nenne an jeder Stelle den Thread und den Puffer, in dem der Frame gerade liegt.
2. **Die drei Uhren:** Welche Uhren gleicht Vergil an, welcher Baustein gehört zu welcher, und was hört man, wenn er fehlt?
3. **Ein Verlust:** Ein Paket geht im WLAN verloren. Was geschieht in den nächsten 50 ms, mit Parität und ohne?
4. **Nebenläufigkeit:** Wo übergibt ein Thread Daten über einen Ring, wo über den Seqlock, wo über eine einzelne atomare Zahl, und warum jeweils gerade so?
5. **Zeit oder Anzahl:** Nenne zwei Stellen, an denen der Code vergangene Zeit misst, statt Ereignisse zu zählen. Was ginge sonst schief?
6. **Einrichten:** Ein Raum hallt nach. Welche Einstellung ist falsch, wie misst man sie, in welche Datei gehört der Wert, und ab wann gilt er?
7. **Betrieb:** Ein Raspberry Pi startet ohne Soundkarte, und nach einer Minute steckt jemand sie an. Was geschieht der Reihe nach?
8. **Entscheidungen:** Nenne drei Entscheidungen aus Kapitel 14 des Handbuchs mit ihrer Begründung.
"""),
]

tour = {
    "$schema": "https://aka.ms/codetour-schema",
    "title": "Vergil: Geführte Tour durch Code und Konfiguration",
    "description": "Ein Block Ton vom Mikrofon bis zum Lautsprecher, dann Steuerung, Konfiguration und Tests, "
                   "in 28 Stationen. Begleitet docs/tour/tour.typ und das Systemhandbuch.",
    "isPrimary": True,
    "steps": steps,
}

out = ROOT / ".tours" / "vergil.tour"
out.parent.mkdir(exist_ok=True)
out.write_text(json.dumps(tour, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
print(f"{out}: {len(steps)} steps")
