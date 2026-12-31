#import "../../vorlage.typ": *

= Uhrenabgleich <kap-uhren>

Ein Zeitstempel ist nur so viel wert wie die Uhr, mit der man ihn liest. Dieses Kapitel zeigt, wie ein Empfänger die Uhr des Senders kennenlernt, ohne seine eigene zu verstellen: wie gemessen wird, wie aus vielen verrauschten Messungen eine Schätzung wird und was passiert, wenn die Messungen ausbleiben.

Das Verfahren ähnelt dem Precision Time Protocol (PTP), ist aber viel kleiner. Der Sender ist der *Master*, jeder Empfänger ein *Slave*. Der Master weiß nichts über seine Slaves und führt keine Liste. Er beantwortet nur Anfragen.

== Vier Zeitstempel <kap-uhren-messung>

#figure(
  sequenz(
    (([Master (Sender)], farbe.sender), ([Slave (Empfänger)], farbe.empfang)),
    (
      (0, 0, [$t_1$: Uhr lesen], farbe.uhr),
      (0, 1, [`Sync` mit $t_1$], farbe.netz),
      (1, 1, [$t_2$: Ankunft], farbe.uhr),
      (none, none, [bis zu 125 ms später]),
      (1, 1, [$t_3$: Uhr lesen], farbe.uhr),
      (1, 0, [`DelayReq`], farbe.netz),
      (0, 0, [$t_4$: Ankunft], farbe.uhr),
      (0, 1, [`DelayResp` mit $t_4$], farbe.netz),
    ),
    breite: 7.5, abstand: 0.66,
  ),
  caption: [Eine Messung. $t_1$ und $t_4$ stammen von der Uhr des Masters, $t_2$ und $t_3$ von der des Slaves.],
) <abb-austausch>

Aus den vier Zeiten entstehen zwei Differenzen, eine je Richtung:

$ a = t_2 - t_1 = "Laufzeit" + "Offset", quad quad b = t_4 - t_3 = "Laufzeit" - "Offset" $

„Offset“ heißt hier: um wie viel die Uhr des Slaves vorgeht. Sind beide Laufzeiten gleich, lassen sich Offset und Laufzeit trennen:

$ "Offset" = (a - b) / 2, quad quad "Laufzeit" = (a + b) / 2 $

#auszug("clocksync/clock_sync.cpp", "            const auto t4 = std::chrono::nanoseconds{", bis: "            servo_.addSample(", markiert: ("offset = (a - b) / 2",))

Das Ergebnis ist ein Punktepaar: Zum lokalen Zeitpunkt `L`, in der Mitte zwischen $t_2$ und $t_3$, zeigte die Uhr des Masters `M`.

Beide Seiten senden alle 125 ms, das ergibt acht Messungen je Sekunde. Der Slave streut den Abstand seiner Anfragen zufällig zwischen dem 0,5- und dem 1,5-Fachen. Sonst könnten mehrere Slaves dauerhaft im selben Moment fragen und sich gegenseitig stören. Ist das letzte `Sync` älter als zwei Intervalle, wird die Messung verworfen: In dieser Zeit wären die Uhren schon wieder auseinandergelaufen.

#vorsicht[Die Rechnung setzt gleiche Laufzeiten in beiden Richtungen voraus. Ist der Hinweg um 100 µs länger als der Rückweg, liegt der Offset um 50 µs daneben, und keine Zahl im Protokoll verrät es. Diesen Fehler kann kein Zwei-Wege-Verfahren erkennen. Mildernd wirkt: Haben alle Empfänger dieselbe Schieflage, etwa weil alle gleich angebunden sind, hebt sie sich zwischen ihnen auf.]

== Der Servo <kap-uhren-servo>

Einzelne Messungen streuen um viele Mikrosekunden, im WLAN um Millisekunden. Der `Servo` macht daraus eine Gerade, die *Abbildung*:

#auszug("include/servo.h", "struct ClockMapping {")

`localRef` und `masterRef` sind ein Punkt auf der Geraden, `skew` ihre Steigung minus eins. Damit lässt sich jeder lokale Zeitpunkt umrechnen, auch einer in der Zukunft:

#auszug("clocksync/servo.cpp", "double localToMaster(double local")

=== Der Start: die beste von acht Messungen

Bevor geregelt werden kann, braucht es einen Anfangswert. Der Servo sammelt acht Messungen und nimmt die mit der *kürzesten* Laufzeit. Eine kurze Laufzeit heißt, dass das Paket nirgends warten musste, weder im Switch noch im Betriebssystem. Mittelwert oder Median wären schlechter: Verzögerungen gehen immer nur in eine Richtung, sie machen eine Messung nie zu schnell.

=== Was die Laufzeit erklärt, zählt nicht <kap-uhren-zweifel>

Auch danach verrät jede Messung selbst, wie weit ihr zu trauen ist. Dauert ein Weg um $d$ länger, wird die Laufzeit um $d\/2$ zu lang gemessen, und der Offset liegt um $d\/2$ daneben. Werden beide Wege aufgehalten, heben sich die Fehler im Offset teilweise auf, in der Laufzeit nie. Ein Offset ist also höchstens um so viel falsch, wie seine Laufzeit über der kürzesten der letzten 64 Messungen liegt. Bis dahin sagt eine Abweichung nichts über die Uhren. Nur was darüber hinausgeht, zählt:

#auszug("clocksync/servo.cpp", "    const double predicted = localToMaster(localSeconds, *current_);", bis: "    const double e = std::copysign(", markiert: ("const double doubt",))

Verloren geht dadurch nichts. Laufen die Uhren wirklich auseinander, wächst die Abweichung weiter, bis keine Laufzeit sie mehr erklärt.

In das Fenster gehen alle Messungen ein, auch die ohne Aussage. Täten sie es nicht, stünde dort nach einem dauerhaften Anstieg der Laufzeit für immer die alte, kürzere, und jede neue Messung gälte als zweifelhaft.

=== Warum es kein Sieb gibt

Näher läge es, Messungen mit langer Laufzeit wegzuwerfen. Das tat der Servo anfangs auch, mit einer Grenze für jede Richtung. Daran waren zwei Dinge falsch:

- *Das Sieb brauchte 16 Messungen Anlauf.* Gerade in diesen zwei Sekunden folgt der Servo am schnellsten. Auf einem ausgelasteten Rechner konnten aufgehaltene Messungen die Gerade um bis zu 57 ms verbiegen.
- *Das Sieb verwechselte Uhr und Weg.* In $a$ und $b$ steckt nicht nur die Laufzeit, sondern auch der Offset. Stellt NTP die Geschwindigkeit einer Systemuhr nach, ändern sich beide, obwohl die Wege gleich lang bleiben. Das Sieb hielt das für eine längere Laufzeit und verwarf gute Messungen gerade dann, wenn sie gebraucht wurden. Ging eine Uhr plötzlich 400 ppm anders, lag der Ton bis zu 3,4 ms daneben. Ohne Sieb sind es 0,2 ms.

=== Die Regelung

Was übrig bleibt, speist einen PI-Regler. Er zieht Punkt und Steigung der Geraden ein Stück nach:

#auszug("clocksync/servo.cpp", "    const double T = localSeconds - corrected_;", bis: "    current_->skew     += gainI * e;", markiert: ("const double bw", "current_->masterRef = predicted + gainP * e;", "current_->skew     += gainI * e;"))

Die Bandbreite fällt mit der Zeit von 0,5 Hz auf 0,05 Hz. Am Anfang lernt der Servo schnell, später zählt eine einzelne Messung kaum noch. `T` ist die Zeit seit der letzten Messung, die etwas beigetragen hat. Messungen ohne Aussage verbrauchen sie nicht, und die nächste brauchbare zählt entsprechend mehr.

=== Sprünge

Springt die Uhr des Masters, etwa weil sein Rechner neu gestartet wurde oder ein anderer Sender übernimmt, liegen alle Messungen weit daneben. Als Sprung gilt, wenn fünf Messungen in Folge um mehr als 1 ms danebenliegen, ohne dass ihre Laufzeit das erklärt. Der Servo wirft seine Schätzung weg und beginnt von vorn. Jede neue Schätzung bekommt eine neue Nummer, die `generation`. Wer die Abbildung benutzt, erkennt daran, dass zwischen zwei Werten ein Sprung liegen kann, und richtet sich neu aus, statt ihm hinterherzuregeln (@kap-wiedergabe). Gut eine halbe Sekunde dauert es, den Sprung zu erkennen, eine weitere bis zur neuen Schätzung.

== Zustände <kap-uhren-zustaende>

#figure(
  diagram(
    spacing: (36mm, 13mm),
    node-stroke: 0.7pt, node-inset: 7pt, node-corner-radius: 3pt, edge-stroke: 0.8pt,
    node((0, 0), [`Unsynced`], name: <u>, fill: hell(farbe.fehler)),
    node((1, 0), [`Acquiring`], name: <a>, fill: hell(farbe.uhr)),
    node((2, 0), [`Locked`], name: <l>, fill: hell(farbe.empfang)),
    node((1.5, 1), [`Holdover`], name: <h>, fill: hell(farbe.audio)),
    edge(<u>, <a>, "-|>", klein[8 Messungen]),
    edge(<a>, <l>, "-|>", klein[8 s und 32 Messungen]),
    edge(<l>, <u>, "-|>", bend: -35deg, klein[fünfmal über 1 ms daneben]),
    edge(<a>, <h>, "<|-|>"),
    edge(<l>, <h>, "<|-|>", klein[2 s ohne Messung], label-side: left),
  ),
  caption: [Die Zustände des Uhrenabgleichs. Eine Abbildung gibt es in allen außer `Unsynced`.],
)

Bleiben die Messungen aus, geht nichts kaputt. Die Gerade gilt weiter, und die Quarze ändern ihre Geschwindigkeit nur langsam. Nach zwei Sekunden meldet `ClockSync::state()` den Zustand `Holdover` und dazu, wie lange er schon dauert. Der Servo selbst kann das nicht merken, weil er nur läuft, wenn eine Messung kommt:

#auszug("clocksync/servo.cpp", "State withHoldover(State::Value servo")

== Bessere Zeitstempel vom Kernel <kap-uhren-kernel>

Der Zeitpunkt $t_2$ entsteht, wenn der Thread aufgewacht ist und die Uhr liest. Zwischen der Ankunft und diesem Moment liegt die Zeit, die das Betriebssystem zum Wecken braucht. Mit `--kernelTimestamps` bittet Vergil den Kernel, jedes Datagramm schon bei der Ankunft zu stempeln.

Der Haken: Diese Stempel stammen oft von einer *anderen* Uhr. Unter Linux ist es die Uhrzeit (`CLOCK_REALTIME`), unter macOS eine Uhr, die beim Schlafen anders zählt. `TimestampedReceiver` nimmt deshalb nichts an, sondern misst:

- Den Abstand zwischen beiden Uhren bestimmt er selbst und frischt ihn regelmäßig auf.
- Die ersten 16 Datagramme sind eine *Probezeit*. Die Stempel werden mit der eigenen Uhr verglichen, aber noch nicht benutzt.
- Danach wird jeder einzelne Stempel geprüft. Acht unplausible in Folge führen zurück in die Probezeit.
- Über 30 Sekunden vergleicht er die Geschwindigkeit beider Uhren. Geht die fremde etwas schneller, rechnet er das heraus.

Voreingestellt sind Kernel-Stempel aus. Nützlich sind sie vor allem, wenn alle Geräte sie beherrschen. Hat nur eine Seite welche, sind Hin- und Rückweg erst recht ungleich.

== Weitergabe an den Audiothread

Der Uhren-Thread schreibt die Abbildung, der Audiothread liest sie bei jedem Callback. Sie besteht aus vier Werten, die zusammenpassen müssen, und der Audiothread darf nicht warten. Dafür dient ein *Seqlock*, den @kap-nebenlaeufigkeit-seqlock erklärt.

#entscheidung(
  [Ein eigener Uhrenabgleich statt PTP oder NTP],
  lage: [Alle Empfänger müssen die Zeit des Senders auf deutlich unter eine Millisekunde kennen.],
  optionen: [(a) Die Systemuhren mit PTP (`ptp4l`) oder NTP (`chrony`) stellen und deren Zeit benutzen. (b) Ein eigenes, kleines Protokoll im Programm.],
  wahl: [(b). Es braucht keine Rechte, keine Einrichtung und keine Hardware, und es läuft auf drei Betriebssystemen gleich. Außerdem kommt es nur auf die Uhr *dieses Senders* an, nicht auf die Weltzeit. Die Systemuhr bleibt unberührt. Der Preis: Ohne Hardware-Zeitstempel bleibt die Genauigkeit bei einigen zehn Mikrosekunden statt darunter. Für Lautsprecher in Räumen reicht das weit.],
  beleg: [#ort("include/clock_sync.h", "class ClockSync {"), #ort("clocksync/servo.cpp", "void Servo::addSample(")],
)

#fragen(
  [Der Hinweg eines Pakets dauert 300 µs, der Rückweg 200 µs, die Uhren gehen gleich. Welchen Offset misst der Slave?],
  [Warum beginnt der Servo mit der Messung der kürzesten Laufzeit und nicht mit dem Mittelwert?],
  [Warum verwirft der Servo Messungen mit langer Laufzeit nicht einfach?],
  [Was bedeutet `Holdover`, und warum spielt der Empfänger dabei weiter?],
  [Warum werden Kernel-Zeitstempel nicht einfach geglaubt?],
  [Eine Messung liegt 3 ms neben der Vorhersage. Ihre Laufzeit war 4 ms länger als die kürzeste im Fenster. Was macht der Servo damit?],
)
