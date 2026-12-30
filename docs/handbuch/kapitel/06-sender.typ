#import "../../vorlage.typ": *

= Der Sender <kap-sender>

Der Sender hat zwei Aufgaben: jedem Paket den richtigen Zeitpunkt mitzugeben und es rechtzeitig loszuschicken. Die erste ist die schwierigere.

== Der Callback <kap-sender-callback>

#auszug("sender/sender.cpp", "void onCapture(void* user", davor: 2, markiert: ("trackCaptureClock", "s.ring->claim()", ".t       =", "s.ready->release()"))

Alles geschieht ohne Warten und ohne Speicheranforderung:

+ Der erste Schritt ist die Uhr. Er steht vor allem anderen, damit die Zeitachse auch dann weiterläuft, wenn das Paket danach verworfen wird.
+ `claim()` gibt einen Platz in einem vorab angelegten Ring zurück. Das Paket entsteht direkt dort. Ist der Ring voll, wird es gezählt und verworfen; `sequence` zählt trotzdem weiter, damit die Empfänger die Lücke bemerken.
+ Der Stempel `t` ist die geglättete Aufnahmezeit plus die Latenz, ausgedrückt in Nanosekunden der Masterzeit. Die Uhr des Senders *ist* die Masterzeit, umzurechnen gibt es nichts.
+ `commit()` macht das Paket für den Sendethread sichtbar, `release()` weckt ihn.

== Das Zeitfilter in der Praxis <kap-sender-filter>

@kap-grundlagen-dll hat das Zeitfilter vorgestellt. Der Sender lässt damit die Zeiten seiner Callbacks auf eine glatte Linie fallen. Das ist nötig, weil *jeder* Empfänger diesen Stempeln folgt: Zittert der Stempel, zittern alle.

=== Ausreißer

Ein ausgelasteter Rechner lässt einen Callback auch einmal 300 ms zu spät kommen. In einer frühen Fassung folgte das Filter dem brav. Ein einziger solcher Ausreißer verbog Phase *und* Rate für viele Sekunden, im Extremfall hielt das Filter eine 48-kHz-Karte für eine mit 27 kHz. Heute gilt:

#auszug("include/time_filter.h", "        if (error_ > outlier_) {", bis: "            lost_ = sum_ / count_ < -outlier_;", markiert: ("t1_ += e2_;", "lost_ = t - steadySince_", "lost_ = sum_ / count_"))

- Kommt ein Callback mehr als 20 ms (oder zwei Perioden) zu spät, zählt die *Vorhersage*, nicht die Messung. Ein so großer Fehler sagt etwas über den Rechner aus, nicht über den Quarz der Karte.
- Die geschätzte Rate darf höchstens 0,5 % vom Nennwert abweichen. So ungenau ist keine Soundkarte.
- Nach einem Schluckauf holt der Treiber alle aufgestauten Callbacks in einem Rutsch nach, und der Abstand zur Linie schrumpft sofort. Bleibt er dagegen 50 ms lang etwa gleich, hat die Karte wirklich Ton verloren, und die alte Linie stimmt nicht mehr. Das Filter meldet `lost()`. Nach einer Viertelsekunde abseits der Linie meldet es das in jedem Fall.
- Zu *früh* ruft kein Rechner einen Callback auf, auch kein ausgelasteter. Kommen Callbacks im Mittel mehr als 20 ms zu früh, liegt also die Linie falsch, etwa weil schon der allererste Callback verspätet war. Auch das meldet `lost()`, und zwar sofort.

#merke[`lost()` misst die *vergangene Zeit*, nicht die Zahl der Callbacks. Nach einer Blockade kommen viele davon fast gleichzeitig. Wer sie zählt, hält einen Schluckauf für einen dauerhaften Verlust.]

=== Verspätete Callbacks <kap-sender-verspaetung>

Auch Verspätungen unter 20 ms verbiegen die Linie, vor allem in den ersten Sekunden, in denen das Filter schnell folgt. Auf einem ausgelasteten Rechner lag sie dann bis zu 13 ms daneben. Dagegen hilft dieselbe Beobachtung wie eben: Störungen haben eine Richtung. `count` entscheidet, wie viel von einem Fehler zählt:

#auszug("include/time_filter.h", "    double count(double t) noexcept {", davor: 1, markiert: ("const double limit", "return std::min(sum_"))

- *Eine Verspätung zählt höchstens 0,5 ms* (`kLateSeconds`). Kommt ein Callback dagegen zu früh, zählt der ganze Fehler. So bleibt die Linie bei den pünktlichen Callbacks.
- *Was alle gemeinsam haben, zählt trotzdem.* Kam in der letzten halben bis ganzen Sekunde selbst der pünktlichste Callback 3 ms zu spät, lag das nicht am Rechner. Die Karte hat dann ein wenig Ton verloren, und die Linie rückt nach. Die kleinste Verspätung steht in `least_` und `leastBefore_`.
- *Callbacks desselben Augenblicks zählen als einer.* Manche Geräte verlangen mehr als einen Block auf einmal und lösen dafür mehrere Callbacks direkt nacheinander aus. Die ersten davon sind gegenüber der Linie zu spät, die letzten zu früh, ohne dass etwas gestört wäre. Deshalb zählt nur ihr Mittelwert.

Der Preis: Verliert die Karte weniger als 20 ms Ton, folgt die Linie eine halbe bis ganze Sekunde später, als sie es ohne diese Regel täte.

=== Ein neuer Anfang heißt neue Session

Meldet das Filter `lost()` oder ändert sich die Blockgröße, springt die Zeitachse. Der Sender beginnt dann eine neue `session`. Die Empfänger verstehen das als „ab hier gilt eine neue Zeitachse“ und richten sich neu aus, statt dem Sprung mühsam hinterherzuregeln.

== Die Latenz <kap-sender-latenz>

Die Latenz `L` ist die Zeit von der Aufnahme bis zum Lautsprecher. Genau genommen zählt sie ab dem Callback, der den Block abliefert; die 5 ms, in denen sich der Block füllt, kommen davor hinzu. In `L` muss alles Platz finden, was danach geschieht:

#figure(
  table(
    columns: (auto, auto, 1fr),
    table.header[Anteil][Größe][Anmerkung],
    [Netz], [unter 1 ms, im WLAN stoßweise viel mehr], [],
    [Reparatur], [bis 40 ms], [`group` × `stride` × 5 ms, siehe unten.],
    [Reserve im Ring], [rund 20 ms], [Zwei Callbacks und zwei Pakete.],
    [Ausgabelatenz], [einige bis viele ms], [Vom Callback bis zum Schall, je Gerät verschieden.],
  ),
  caption: [Woraus die Latenz besteht. Mit 100 ms bleibt für gewöhnliche Netze Spielraum.],
)

`L` ist für alle Empfänger gleich und steht nicht zur Verhandlung. Nur so können alle gleichzeitig spielen, ohne voneinander zu wissen. Die Obergrenze setzt der Ring der Empfänger: etwa 600 ms bei 48 kHz. Verlangt man mehr, weigert sich der Sender beim Start, denn kein Empfänger könnte so viel zwischenspeichern.

== Der Sendethread

Ein eigener Thread leert den Ring. Er schläft auf einem Semaphor, den der Callback je Paket einmal freigibt:

#auszug("sender/sender.cpp", "    void run() {", davor: 1, markiert: ("ready_.acquire()", "fec_.add(datagram)"))

== Verschränkte Parität <kap-sender-fec>

Verluste repariert Vergil ohne Rückfrage. Der Sender schickt zu je vier Paketen ein fünftes, ihr bitweises XOR. Fehlt eines der vier, ergibt das XOR der übrigen vier genau das fehlende:

$ P = A xor B xor C xor D quad quad => quad quad B = P xor A xor C xor D $

Das hilft nur gegen *einen* Verlust je Gruppe. Im WLAN gehen aber oft zwei Pakete hintereinander verloren. Deshalb sind die Gruppen *verschränkt*: Benachbarte Pakete gehören zu verschiedenen Gruppen.

#figure(
  cetz.canvas(length: 1cm, {
    import cetz.draw: *
    let kasten(x, name, c, verloren: false) = {
      rect((x, 0), (x + 0.86, 0.8), fill: if verloren { white } else { hell(c) }, radius: 0.06,
        stroke: if verloren { (paint: farbe.fehler, dash: "dashed", thickness: 1pt) } else { 0.7pt + c })
      content((x + 0.43, 0.4), text(size: 8.5pt, fill: if verloren { farbe.fehler } else { black }, name))
    }
    for i in range(9) {
      kasten(i * 0.98, str(i), if calc.rem(i, 2) == 0 { farbe.sender } else { farbe.empfang }, verloren: i == 3 or i == 4)
    }
    kasten(9 * 0.98, [P#sub[A]], farbe.sender)
    kasten(10 * 0.98, [9], farbe.empfang)
    kasten(11 * 0.98, [P#sub[B]], farbe.empfang)
    let bogen(von, nach, y, c) = {
      line((von * 0.98 + 0.43, if y > 0 { 0.84 } else { -0.04 }), (von * 0.98 + 0.43, y), (nach * 0.98 + 0.43, y), (nach * 0.98 + 0.43, if y > 0 { 0.84 } else { -0.04 }), stroke: 0.7pt + c)
    }
    for i in (0, 2, 4, 6) { bogen(i, 9, 1.35, farbe.sender) }
    for i in (1, 3, 5, 7) { bogen(i, 11, -0.55, farbe.empfang) }
    content((5.5, 1.6), text(size: 8pt, fill: farbe.sender)[Gruppe A: 0, 2, 4, 6])
    content((5.5, -0.82), text(size: 8pt, fill: farbe.empfang)[Gruppe B: 1, 3, 5, 7])
  }),
  caption: [Vier Pakete je Gruppe, Abstand zwei. Gehen 3 und 4 zusammen verloren, fehlt jeder Gruppe nur eines, und beide lassen sich zurückrechnen.],
) <abb-fec>

Das Paritätspaket geht nicht sofort nach dem letzten Paket seiner Gruppe hinaus, sondern erst nach dem ersten der nächsten Runde. Sonst könnte ein und derselbe Aussetzer das letzte Paket und dessen Parität treffen.

#figure(
  table(
    columns: (auto, auto, auto, 1fr),
    table.header[`--fec`][`--fecStride`][Mehrverkehr][hilft gegen, braucht],
    [4], [2], [25 %], [bis 2 Pakete in Folge, 40 ms (Voreinstellung)],
    [4], [4], [25 %], [bis 4 Pakete in Folge, 80 ms],
    [2], [2], [50 %], [bis 2 Pakete in Folge, 20 ms],
    [0], [], [keiner], [nichts],
  ),
  caption: [Einstellungen der Fehlerkorrektur, Zeiten bei 48 kHz.],
)

Braucht eine Reparatur mehr als die halbe Latenz, warnt der Sender beim Start. Sie käme dann oft zu spät.

#entscheidung(
  [Parität statt Wiederholung],
  lage: [Im WLAN gehen Multicast-Pakete verloren, oft mehrere in Folge.],
  optionen: [(a) Fehlende Pakete nachfordern. (b) Jedes Paket doppelt schicken. (c) Reed-Solomon-Codes. (d) Verschränktes XOR.],
  wahl: [(d). Nachfordern braucht einen Rückkanal, und bei zwanzig Empfängern fordern viele zugleich nach. Doppelt senden kostet 100 % statt 25 % mehr Verkehr. Reed-Solomon repariert mehr, ist aber deutlich aufwendiger. XOR ist eine Zeile Code und schützt genau vor dem, was vorkommt: kurze Bündel.],
  beleg: [#ort("streaming/fec.cpp", "FecEncoder::add("), #ort("include/fec.h", "// Forward error correction")],
)

== Anfang und Ende

Die Reihenfolge beim Start ist mit Bedacht gewählt. Der Uhrenabgleich läuft vor dem ersten Stempel, damit Empfänger sich schon einstellen können. Der Sendethread läuft vor der Aufnahme, weil er abholt, was der Callback ablegt. Beim Beenden geht es andersherum: erst die Quelle, dann der Verbraucher, zuletzt die Uhr.

Danach meldet sich der Sender jede Sekunde auf dem Steuerkanal (@kap-steuerung) und schreibt am Ende eine Zeile mit Zählern. Steht dort bei `dropped packets` etwas anderes als 0, kam der Sendethread nicht nach.

Statt des Eingangs sendet `--testSignal` einen Rauschimpuls von 10 ms zu Beginn jeder Sekunde. Er ist immer derselbe. Rauschen enthält alle Frequenzen, darum lässt sich sein Zeitpunkt in einer Aufnahme sehr genau finden. Smoke-Test und Kalibrierung bauen darauf auf.

#fragen(
  [Warum liest der Callback die Uhr, noch bevor er prüft, ob Platz im Ring ist?],
  [Was wäre die Folge, wenn der Sender die rohen Callback-Zeiten als Stempel verschickte?],
  [Warum misst `lost()` Zeit und nicht Callbacks?],
  [Welche Verluste kann `--fec 4 --fecStride 2` nicht reparieren?],
  [Warum darf die Reparatur nicht länger dauern als die Latenz?],
  [Warum zählt ein verspäteter Callback höchstens 0,5 ms, ein zu früher aber ganz?],
)
