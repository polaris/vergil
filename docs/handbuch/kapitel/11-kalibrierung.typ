#import "../../vorlage.typ": *

= Kalibrierung <kap-kalibrierung>

Vergil weiß genau, wann der Audio-Callback einen Frame bekommt. Es weiß *nicht*, wann der Schall den Lautsprecher verlässt. Dazwischen liegen Puffer im Treiber, der Wandler, manchmal ein Verstärker mit eigener Signalverarbeitung. Diese *Ausgabelatenz* reicht von wenigen bis weit über hundert Millisekunden. Kein Protokoll kann sie messen, denn sie liegt hinter der letzten Stelle, die das Programm sieht.

Zwei gleiche Geräte haben ungefähr denselben Wert und klingen auch ohne Kalibrierung zusammen. Bei verschiedenen Geräten führt kein Weg an der Messung vorbei. Dafür gibt es `vergil-calibrate`: Es hört hin.

== So wird gemessen <kap-kalibrierung-ablauf>

```console
$ vergil-sender --testSignal                          # statt des Eingangs
$ vergil-calibrate --inputDevice "Mikrofon"           # auf irgendeinem Rechner im Netz
```

Das Mikrofon steht vor dem Lautsprecher. Mit mehreren Räumen trägt man es von einem zum anderen und misst jeden für sich mit `-r NAME`. Hört ein Mikrofon alle, misst ein einziger Aufruf ohne `-r` sie nacheinander.

#figure(
  diagram(
    spacing: (9mm, 9mm),
    node-stroke: 0.7pt, node-inset: 6pt, node-corner-radius: 3pt, edge-stroke: 0.8pt,
    node((0, 0), align(center)[*Pakete* \ #klein[wann ist der Impuls fällig?]], name: <p>, width: 44mm, fill: hell(farbe.netz)),
    node((1, 0), align(center)[*Uhrenabgleich* \ #klein[fällig in lokaler Zeit]], name: <u>, width: 42mm, fill: hell(farbe.uhr)),
    node((0, 1), align(center)[*Aufnahme* \ #klein[Samples und Callback-Zeiten]], name: <a>, width: 44mm, fill: hell(farbe.audio)),
    node((1, 1), align(center)[*Korrelation* \ #klein[wann war er zu hören?]], name: <k>, width: 42mm, fill: hell(farbe.audio)),
    node((2, 0.5), align(center)[*Differenz* \ #klein[Median über 10 Impulse]], name: <d>, width: 40mm, fill: hell(farbe.empfang)),
    edge(<p>, <u>, "-|>"), edge(<a>, <k>, "-|>"), edge(<u>, <d>, "-|>"), edge(<k>, <d>, "-|>"),
  ),
  caption: [Zwei Wege zum selben Impuls: angekündigt und gehört.],
)

+ Das Programm folgt der Uhr des Senders wie ein Empfänger. Darum kann es auf jedem Rechner laufen.
+ Es liest die Audiopakete mit. Beginnt in einem der Rauschimpuls, sagt dessen Zeitstempel, wann er zu hören sein *soll*.
+ Es schaltet alle anderen Empfänger stumm und nimmt auf.
+ Es sucht jeden Impuls in der Aufnahme. Die Differenz ist die Verspätung.
+ Es gibt den Median aus und schlägt einen neuen Wert für `outputLatency` vor. Danach hebt es die Stummschaltung wieder auf, auch nach Strg+C.

Ein zweiter Durchlauf mit dem neuen Wert ist die Probe: Alle Räume sollten nun denselben Rest zeigen.

== Wann war der Impuls zu hören? <kap-kalibrierung-analyse>

Zwei Rechnungen machen die Messung genauer als eine einzelne Beobachtung.

*Die Uhr der Aufnahme.* Das Mikrofon liefert Blöcke, und die Zeiten ihrer Callbacks zittern. Die Samples selbst sind gleichmäßig. `fitSampleClock` legt eine Gerade durch alle Callback-Zeiten, lässt grobe Ausreißer weg und wiederholt das bis zu fünfmal. Danach ist für jedes Sample bekannt, wann es entstand. Es ist dieselbe Idee wie beim Zeitfilter, nur im Nachhinein und mit allen Daten auf einmal.

*Die Lage des Impulses.* Eine Schablone des Impulses wird über die Aufnahme geschoben und an jeder Stelle verglichen. Diese Kreuzkorrelation hat bei Rauschen genau *eine* scharfe Spitze. Eine Parabel durch die drei höchsten Werte findet deren Lage auf Bruchteile eines Samples:

#auszug("calibrate/latency_analysis.cpp", "    // The peak lies between samples: through the three highest runs a parabola.", bis: "    const double fraction")

Ob die Spitze echt ist, entscheidet ihre *Deutlichkeit*: ihre Höhe geteilt durch das mittlere Niveau. Reines Rauschen erreicht zufällig vier bis fünf. Verlangt werden sechs. Gesucht wird nur zwischen 100 ms vor und 500 ms nach dem Termin.

== Was das Mikrofon selbst hinzufügt <kap-kalibrierung-mikrofon>

Auch das Mikrofon hat eine Latenz, und sie steckt in jeder Messung. Trotzdem ist das selten ein Problem:

#merke[Es kommt nicht darauf an, dass alle Werte *richtig* sind. Es kommt darauf an, dass sie alle um *dasselbe* falsch sind. Misst man alle Räume mit demselben Mikrofon im selben Abstand, ist der Fehler überall gleich und fällt beim Vergleich heraus. Alle spielen dann etwas früher als geplant, aber alle zugleich.]

Wer absolute Werte braucht, gibt die Latenz des Mikrofons mit `--inputLatency` an und den Abstand zum Lautsprecher mit `--distance`. Der Schall braucht je Meter knapp 3 ms.

== Wenn die Messung unruhig ist

Streuen die Impulse typischerweise um mehr als 0,5 ms, warnt das Programm. Meist ist dann ein Rechner zu beschäftigt, oder das Audiosystem arbeitet mit ungünstigen Puffern. In einem virtuellen Raum aus zwei PulseAudio-Senken war das deutlich zu sehen: Mit gewöhnlichen Puffern lag die Streuung bei 0,06 ms, mit sehr kleinen (1,25 ms) oder sehr großen (40 ms) wanderten die Werte. Das Programm hat beides gemeldet.

#entscheidung(
  [Messen statt vom Treiber erfragen],
  lage: [Viele Audiosysteme geben auf Anfrage eine Ausgabelatenz an.],
  optionen: [(a) Den Wert des Treibers übernehmen. (b) Mit einem Mikrofon messen.],
  wahl: [(b). Der Treiber kennt nur seinen Teil. Wandler, HDMI-Geräte und Verstärker mit Signalverarbeitung sieht er nicht, und gerade sie bringen die großen Werte. Außerdem prüft die Messung den ganzen Weg auf einmal, vom Sender bis zum Schall.],
  beleg: [#ort("calibrate/calibrate.cpp", "// Measures with a microphone how late"), #ort("include/latency_analysis.h", "inline constexpr double kMinClarity")],
)

#fragen(
  [Warum kann Vergil die Ausgabelatenz nicht selbst berechnen?],
  [Warum ist der Testton ein Rauschimpuls und kein Piepton?],
  [Die Latenz des Mikrofons ist unbekannt. Wann stört das, wann nicht?],
  [Warum folgt das Kalibrierprogramm der Uhr des Senders?],
)
