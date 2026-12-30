#import "../../vorlage.typ": *

= Wiedergabe <kap-wiedergabe>

Hier kommt alles zusammen: der Ring, die Zeitachse, die Uhr des Senders und die eigene Soundkarte. Bei jedem Callback beantwortet der Empfänger eine einzige Frage: *Um wie viel liege ich daneben?* Alles Weitere folgt aus der Antwort.

== Die Frage bei jedem Callback <kap-wiedergabe-fehler>

#figure(
  diagram(
    spacing: (10mm, 9mm),
    node-stroke: 0.7pt, node-inset: 6pt, node-corner-radius: 3pt, edge-stroke: 0.8pt,
    node((0, 0), align(center)[*Callback* \ #klein[Zeitfilter der Karte]], name: <t>, width: 36mm, fill: hell(farbe.audio)),
    node((1, 0), align(center)[*+ Ausgabelatenz* \ #klein[wann es zu hören ist, lokal]], name: <l>, width: 44mm, fill: hell(farbe.audio)),
    node((2, 0), align(center)[*Uhrenabbildung* \ #klein[dasselbe in Masterzeit `m`]], name: <m>, width: 44mm, fill: hell(farbe.uhr)),
    node((2, 1), align(center)[*Zeitachse* \ #klein[welcher Frame ist bei `m` fällig?]], name: <z>, width: 44mm, fill: hell(farbe.empfang)),
    node((1, 1), align(center)[*Vergleich* \ #klein[mit dem nächsten Frame]], name: <v>, width: 44mm, fill: hell(farbe.audio)),
    node((0, 1), align(center)[*Regelkreis* \ #klein[neues Verhältnis]], name: <r>, width: 36mm, fill: hell(farbe.audio)),
    edge(<t>, <l>, "-|>"), edge(<l>, <m>, "-|>"), edge(<m>, <z>, "-|>"), edge(<z>, <v>, "-|>"), edge(<v>, <r>, "-|>"),
  ),
  caption: [Vom Aufruf des Callbacks zum Fehler und weiter zum Stellwert.],
)

#auszug("receiver/playback.cpp", "std::optional<double> Playback::timingError(", davor: 3, markiert: ("heardLocal_ =", "heardMaster_ =", "framesAhead", "inputDistance"))

+ `tD` ist die geglättete Zeit dieses Callbacks, wieder aus einem Zeitfilter wie beim Sender.
+ Plus Ausgabelatenz ergibt den Moment, in dem der erste Frame wirklich zu hören ist.
+ `localToMaster` rechnet ihn in Masterzeit um.
+ `framesAhead` sucht auf der Zeitachse, welcher Frame zu dieser Masterzeit fällig ist, und zieht die Leseposition ab.
+ `inputDistance` berücksichtigt, dass im Resampler noch einige Frames stecken, samt Nachkommastellen.

Das Ergebnis ist eine Anzahl von Frames. *Positiv* heißt: Der fällige Frame liegt weiter vorn, der Empfänger ist zu spät dran. *Negativ* heißt zu früh.

== Die Zeitachse <kap-wiedergabe-zeitachse>

Die `PresentationTimeline` hält die letzten 128 Punkte „Position `k` ist zum Zeitpunkt `t` fällig“. Gefragt wird nach *jetzt*, während die neuesten Punkte rund 100 ms in der Zukunft liegen. Sie sucht die beiden Punkte links und rechts von jetzt und interpoliert dazwischen:

#auszug("include/presentation_timeline.h", "        const double span = b.t - a.t;", bis: "             + static_cast<double>(b.k - a.k)")

Bequemer wäre es, aus den beiden neuesten Punkten zurückzurechnen. Das wäre aber ein grober Fehler: Der kleine Fehler eines Stempels würde sich über 100 ms auf das Zwanzigfache verstärken.

Eine Feinheit steht im Kommentar: Die Positionen werden zuerst als Ganzzahlen voneinander abgezogen und erst danach in `double` umgewandelt. So bleibt der Bruchteil genau, egal wie lange der Strom schon läuft.

== Der Regelkreis <kap-wiedergabe-regelkreis>

`RateLoop` macht aus dem Fehler ein Verhältnis: Eingangsframes je Ausgangsframe. Ist der Empfänger zu spät, liest er etwas schneller, sonst etwas langsamer. Das Verfahren stammt aus Fons Adriaensens Arbeit „Controlling adaptive resampling“.

#figure(
  diagram(
    spacing: (26mm, 12mm),
    node-stroke: 0.7pt, node-inset: 7pt, node-corner-radius: 3pt, edge-stroke: 0.8pt,
    node((0, 0), align(center)[*Waiting* \ #klein[Stille, bis der Frame fällig ist]], name: <w>, width: 36mm, fill: hell(farbe.nutzer)),
    node((1, 0), align(center)[*Settling* \ #klein[0,5 Hz, vier Sekunden]], name: <s>, width: 36mm, fill: hell(farbe.uhr)),
    node((2, 0), align(center)[*Running* \ #klein[0,05 Hz]], name: <r>, width: 28mm, fill: hell(farbe.empfang)),
    edge(<w>, <s>, "-|>", klein[fällig]),
    edge(<s>, <r>, "-|>", klein[4 s]),
    edge(<s>, <w>, "-|>", bend: 40deg),
    edge(<r>, <w>, "-|>", bend: 40deg, klein[über 5 ms daneben, Ring leer oder neue Zeitachse]),
  ),
  caption: [Die Phasen des Regelkreises.],
)

=== Warten und zuschneiden

Am Anfang ist der Ring schon gut gefüllt, denn die Pakete kommen 100 ms vor ihrem Termin. Der Regelkreis gibt Stille aus, bis der nächste Frame an der Reihe ist. Ist er schon überfällig, wirft er die verpassten Frames weg und beginnt genau beim fälligen. Die Regelung muss dann nur noch einen Bruchteil eines Callbacks ausgleichen.

=== Regeln

#auszug("include/rate_loop.h", "        // Second-order lowpass against high-frequency noise, then PI.", bis: "        step.ratio =", markiert: ("integral_ += ki_", "correction_ ="))

Zuerst glättet ein Tiefpass den Fehler, dann folgt ein PI-Regler. Sein integraler Anteil lernt den Unterschied zwischen den Quarzen beider Soundkarten. Nach dem Einschwingen ist der Fehler nahe null, und der integrale Anteil hält allein dagegen.

Die Verstärkungen sind so gewählt, dass der Kreis *kritisch gedämpft* ist: Er nähert sich dem Ziel, so schnell es ohne Überschwingen geht. Aus der Bandbreite $B$ und der Dauer eines Callbacks folgt alles Übrige: $w = 2 pi B T$, der proportionale Anteil ist $2 w$, der integrale $w^2$, beide geteilt durch die Frames je Callback.

=== Neu ausrichten statt nachregeln

Die Korrektur ist auf 0,5 % begrenzt. Ein Fehler von 5 ms bräuchte damit eine volle Sekunde. Ist er größer, wird nicht geregelt, sondern neu begonnen: kurz still, dann an der richtigen Stelle weiter. Dabei bleibt der gelernte Uhrenunterschied erhalten, sodass der Kreis sofort wieder auf der richtigen Geschwindigkeit läuft. Der Zähler `realigns` hält solche Fälle fest.

== Der Resampler <kap-wiedergabe-resampler>

Jeder Ausgangsframe ist eine gewichtete Summe von 64 Eingangsframes. Die Gewichte hängen davon ab, wo zwischen zwei Eingangsframes der gesuchte Zeitpunkt liegt. Sie zur Laufzeit auszurechnen wäre zu teuer. Deshalb gibt es eine Tabelle mit 256 Stufen, zwischen denen linear interpoliert wird:

#auszug("include/resampler.h", "        const double pos = frac_ * static_cast<double>(kPhases);", bis: "            coef[j] = row0[j]")

Drei Eigenschaften sind für den Regelkreis wichtig:

- *Exakter Bedarf.* `inputFor(n)` sagt genau, wie viele Eingangsframes die nächsten `n` Ausgangsframes brauchen. Der Callback liest nie zu viel und nie zu wenig.
- *Bruchteile.* `inputDistance()` liefert die Lage des nächsten Ausgangsframes samt Nachkommastellen. Ohne sie hätte der gemessene Fehler einen langsamen Sägezahn von einem ganzen Frame, den kein Filter entfernen könnte.
- *Beliebiges Verhältnis.* Sendet der Sender mit 44,1 kHz und läuft die Karte mit 48 kHz, ist das Verhältnis eben 0,91875. Umwandlung und Feinregelung sind derselbe Vorgang.

Der Filter selbst ist ein Kompromiss: 64 Werte und ein Kaiser-Fenster mit $beta = 8$ ergeben rund 80 dB Dämpfung. Der Durchlassbereich endet bei 90 % der halben Abtastrate, bei 48 kHz also bei 21,6 kHz.

== Lautstärke

Die Lautstärke kommt ganz zum Schluss. `Gain` bildet Prozent auf einen Faktor ab, und zwar mit der dritten Potenz: 50 % entsprechen dem Faktor 0,125, also −18 dB. Das kommt dem Gehör näher als ein gerader Verlauf. Jede Änderung wird über höchstens 20 ms verteilt, weil ein Sprung knackt. Bei 100 % bleiben die Abtastwerte Bit für Bit unverändert.

== Wenn etwas schiefgeht

#figure(
  table(
    columns: (auto, 1fr, auto),
    table.header[Lage][Reaktion][Zähler],
    [noch keine Uhr], [Stille; der Ring behält die neuesten Frames], [],
    [Frames schon verpasst], [wegwerfen, beim fälligen beginnen], [`trimmed frames`],
    [Frames kamen nach ihrem Termin], [wegwerfen, weiter warten], [`late frames`],
    [Ring leer], [Stille, neu ausrichten], [`underrun frames`],
    [mehr als 5 ms daneben], [neu ausrichten], [`realigns`],
    [Uhrenabbildung gesprungen], [neu ausrichten], [`clock steps`],
    [Soundkarte hat Ton verloren], [Zeitfilter nach 50 ms neu beginnen; der Rest folgt von selbst], [`realigns`],
    [neue Session oder übergelaufener Ring], [Reste der alten Zeitachse wegwerfen, neu ausrichten], [`trimmed frames`],
  ),
  caption: [Störungen der Wiedergabe. Alle führen in denselben Zustand `Waiting`, einen zweiten Weg gibt es nicht.],
) <tab-stoerungen>

#entscheidung(
  [Auf einen Zeitpunkt regeln, nicht auf einen Füllstand],
  lage: [Viele Audioprogramme halten ihren Puffer halb voll. Das gleicht Quarze aus und ist einfach.],
  optionen: [(a) Den Füllstand regeln. (b) Den Zeitpunkt regeln, zu dem ein Frame zu hören ist.],
  wahl: [(b). Mit (a) spielt jeder Empfänger stabil, aber keiner weiß, *wann*. Zwei Empfänger mit halb vollem Puffer können 30 ms auseinanderliegen. Erst der gemeinsame Zeitpunkt macht sie synchron. Der Füllstand ergibt sich dann von selbst. Der Regelkreis ist derselbe, nur der Fehler kommt woandersher.],
  beleg: [#ort("include/rate_loop.h", "so a target time and a target fill are the same loop"), #ort("receiver/playback.cpp", "Playback::timingError(")],
)

#fragen(
  [Der Fehler ist +12 Frames. Muss der Empfänger schneller oder langsamer lesen?],
  [Warum wird zwischen zwei Punkten der Zeitachse interpoliert, statt von den neuesten aus zurückzurechnen?],
  [Was hat der integrale Anteil gelernt, wenn der Kreis eingeschwungen ist?],
  [Warum richtet sich der Empfänger bei 8 ms Fehler neu aus, statt zu regeln?],
  [Wie spielt eine 48-kHz-Karte einen Strom mit 44,1 kHz?],
)
