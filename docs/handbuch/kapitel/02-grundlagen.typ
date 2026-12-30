#import "../../vorlage.typ": *

= Grundlagen <kap-grundlagen>

Vergil verbindet vier Gebiete: digitalen Ton, Uhren, Regelungstechnik und Netze. Dieses Kapitel erklärt von jedem so viel, wie nötig ist, um den Rest zu verstehen. Wer eines davon kennt, überspringt den Abschnitt.

== Ton in Blöcken <kap-grundlagen-ton>

Digitaler Ton ist eine Folge von Abtastwerten. Vergil überträgt sie als 16-Bit-Ganzzahlen (`s16`), je Zeitpunkt einen Wert für jeden Kanal. Ein solcher Satz heißt *Frame*. Bei 48.000 Frames je Sekunde und zwei Kanälen sind das 192.000 Bytes je Sekunde, also gut 1,5 Mbit/s.

Eine Soundkarte liefert und verlangt Frames nicht einzeln, sondern in Blöcken, den *Perioden*. Für jede Periode ruft der Treiber eine Funktion auf, den *Audio-Callback*. Vergil bittet um 240 Frames, bei 48 kHz sind das 5 ms.

#figure(
  table(
    columns: (auto, auto, 1fr),
    table.header[Größe][Wert][Bedeutung],
    [Periode], [240 Frames = 5 ms], [So oft wird der Callback aufgerufen, 200-mal je Sekunde.],
    [Nutzlast eines Pakets], [960 Bytes], [240 Frames × 2 Kanäle × 2 Bytes. Ein Paket entspricht einer Periode.],
    [Paket mit Kopf], [996 Bytes], [Dazu 36 Bytes Kopf. Passt mit UDP- und IP-Kopf in einen Ethernet-Rahmen.],
    [Datenrate], [rund 2 Mbit/s], [Mit einem Paritätspaket auf vier Pakete und den Köpfen.],
  ),
  caption: [Zahlen für den Normalfall: 48 kHz, stereo, Voreinstellungen.],
) <tab-zahlen>

Der Callback läuft auf einem Thread, den der Treiber besitzt, und er hat eine harte Frist: Bevor die Karte den vorigen Block ausgespielt hat, muss der nächste fertig sein. Kommt er zu spät, knackt es. Deshalb darf ein Callback nichts tun, was unbestimmt lange dauern kann: keinen Speicher anfordern, auf keinen Lock warten, keine Datei schreiben. @kap-nebenlaeufigkeit zeigt, wie Vergil sich daran hält.

== Keine zwei Uhren laufen gleich <kap-grundlagen-uhren>

Jede Uhr in einem Rechner hängt an einem Quarz, und jeder Quarz weicht ein wenig ab. Üblich sind Abweichungen bis etwa 50 ppm, dazu kommt die Temperatur. Zwei Größen beschreiben das Verhältnis zweier Uhren:

- *Offset:* der Abstand jetzt. Uhr B zeigt 1,3 ms mehr als Uhr A.
- *Skew:* wie schnell sich der Offset ändert. Uhr B geht 20 ppm schneller, also wächst der Abstand um 20 µs je Sekunde.

#figure(
  table(
    columns: (auto, auto, auto, 1fr),
    table.header[Skew][nach 1 Minute][nach 1 Stunde][Wirkung bei zwei Lautsprechern],
    [1 ppm], [0,06 ms], [3,6 ms], [nach einer Stunde als Klangfärbung hörbar],
    [20 ppm], [1,2 ms], [72 ms], [nach einer Minute Verfärbung, nach einer Stunde ein Echo],
    [50 ppm], [3 ms], [180 ms], [nach Minuten ein deutliches Echo],
  ),
  caption: [Was kleine Abweichungen anrichten, wenn niemand sie ausgleicht.],
) <tab-ppm>

Wie genau muss es sein? Stehen zwei Lautsprecher im selben Raum, verschiebt sich schon bei Unterschieden unter einer Millisekunde der Ort, aus dem der Ton zu kommen scheint, und überlagerte Klänge verfärben sich. Ab einigen zehn Millisekunden hört man ein Echo. Zum Vergleich: Schall legt in einer Millisekunde 34 cm zurück. Eine Genauigkeit deutlich unter einer Millisekunde ist also besser, als es die Aufstellung der Lautsprecher je sein wird.

Bei Vergil sind drei Uhren im Spiel, und jede hat ihren eigenen Quarz:

+ Die *Soundkarte des Senders* bestimmt, wie viele Frames je Sekunde wirklich entstehen.
+ Die *Systemuhren* der Rechner. Die des Senders ist die *Masterzeit*.
+ Die *Soundkarte jedes Empfängers* bestimmt, wie viele Frames je Sekunde verbraucht werden.

Entstehen mehr Frames, als verbraucht werden, läuft der Puffer voll, umgekehrt läuft er leer. Das ist der zweite Grund für den Regelkreis: Selbst ein einzelner Empfänger käme ohne ihn nicht aus.

== Zittern und Glätten: das Zeitfilter <kap-grundlagen-dll>

Fragt man in jedem Callback die Uhr, bekommt man keine gleichmäßige Folge. Der Scheduler weckt den Thread mal früher, mal später, oft um hunderte Mikrosekunden. Die Soundkarte selbst läuft aber völlig gleichmäßig. Gesucht ist die glatte Linie hinter den verrauschten Punkten.

Fons Adriaensen beschreibt dafür in „Using a DLL to filter time“ einen Regelkreis zweiter Ordnung. Er führt zwei Schätzungen: den Zeitpunkt $t_1$ des nächsten Callbacks und die Periodendauer $e_2$. Bei jedem Callback vergleicht er die gemessene Zeit $t$ mit der Vorhersage und korrigiert beide ein wenig:

$ e = t - t_1, quad quad t_1 <- t_1 + b e + e_2, quad quad e_2 <- e_2 + c e $

$ b = sqrt(2) omega, quad c = omega^2, quad omega = 2 pi B T $

$B$ ist die *Bandbreite* in Hertz und $T$ die Periodendauer. Eine kleine Bandbreite glättet stark, folgt Änderungen aber langsam. Vergil beginnt mit 1 Hz, damit sich die Linie nach dem Start schnell einstellt. Von dort fällt die Bandbreite stetig auf 0,05 Hz: Nach zwei Sekunden sind es noch 0,4 Hz, nach zehn 0,06 Hz.

#figure(
  cetz.canvas(length: 1cm, {
    import cetz.draw: *
    line((0, 0), (11, 0), mark: (end: ">", fill: black), stroke: 0.5pt)
    content((11, -0.3), anchor: "east", text(size: 8pt)[Callback Nr.])
    line((0, 0), (0, 4.4), mark: (end: ">", fill: black), stroke: 0.5pt)
    content((0.15, 4.3), anchor: "west", text(size: 8pt)[Zeit])
    line((0.3, 0.3), (10.6, 4.2), stroke: 1.1pt + farbe.audio)
    let zittern = (0.10, 0.32, 0.05, 0.22, 0.48, 0.08, 0.26, 0.12, 0.95, 0.10, 0.30, 0.06, 0.20)
    for (i, z) in zittern.enumerate() {
      let x = 0.6 + i * 0.78
      let y = 0.3 + (x - 0.3) * 3.9 / 10.3
      line((x, y), (x, y + z), stroke: (paint: luma(170), thickness: 0.5pt))
      circle((x, y + z), radius: 0.055, fill: if z > 0.9 { farbe.fehler } else { farbe.sender }, stroke: none)
    }
    content((7.4, 4.05), anchor: "east", text(size: 8pt, fill: farbe.fehler)[Ausreißer: hier zählt die Vorhersage])
    content((9.2, 3.0), anchor: "west", text(size: 8pt, fill: farbe.audio)[Linie des Filters])
    content((3.6, 0.75), anchor: "west", text(size: 8pt, fill: farbe.sender)[gemessene Zeiten: nie zu früh, oft zu spät])
  }),
  caption: [Das Zeitfilter legt eine Linie durch die Zeiten der Callbacks. Ihre Steigung ist die wahre Periodendauer der Soundkarte, gemessen mit der Uhr des Rechners.],
) <abb-dll>

Aus der Steigung liest man nebenbei die wahre Abtastrate der Karte ab, etwa 47.998,7 statt 48.000 Hz. Wie das Filter mit Ausreißern und Verspätungen umgeht, steht in @kap-sender-filter.

== Regelkreise <kap-grundlagen-regler>

Dreimal im System steht derselbe Baustein: ein Regler mit proportionalem und integralem Anteil (PI-Regler). Er misst eine Abweichung und stellt daran.

- Der *proportionale* Anteil reagiert auf die Abweichung jetzt. Allein bliebe immer ein Rest übrig, sobald eine dauernde Kraft dagegen wirkt, hier der Skew.
- Der *integrale* Anteil summiert die Abweichung auf. Er lernt die dauernde Kraft und hält dagegen, auch wenn die Abweichung null ist.

#figure(
  table(
    columns: (auto, 1fr, 1fr, auto),
    table.header[Regler][misst][stellt][Kapitel],
    [Zeitfilter], [Callback-Zeit gegen Vorhersage], [nächsten Zeitpunkt und Periodendauer], [@kap-sender],
    [Servo], [Masterzeit gegen Schätzung], [Offset und Skew der Systemuhr], [@kap-uhren],
    [Regelkreis der Wiedergabe], [fälligen Frame gegen gespielten Frame], [Verhältnis des Resamplers], [@kap-wiedergabe],
  ),
  caption: [Die drei Regler in Vergil.],
)

Jeder hat eine Bandbreite, und die Wahl ist immer derselbe Kompromiss: Schnelle Regler folgen dem Rauschen, langsame brauchen lange zum Einschwingen. Vergil löst ihn überall gleich: am Anfang schnell, dann langsam.

== Resampling <kap-grundlagen-resampling>

Um Ton geringfügig schneller oder langsamer abzuspielen, braucht man Werte *zwischen* den Abtastwerten. Das leistet ein Resampler. Nach dem Abtasttheorem ist der Verlauf zwischen den Werten eindeutig bestimmt: Jeder Zwischenwert ist eine gewichtete Summe aller Abtastwerte, gewichtet mit der Funktion $"sinc"(x) = sin(pi x) \/ (pi x)$. Praktisch beschränkt man die Summe auf ein Fenster. Vergil nimmt 64 Werte und die Kaiser-Fensterfunktion.

Das Verhältnis „Eingangsframes je Ausgangsframe“ darf sich bei jedem Aufruf ändern. Vergil verändert es um höchstens 0,5 %. Das entspräche einem Zwölftel eines Halbtons, wird im eingeschwungenen Zustand aber nie erreicht: Dort geht es um wenige zehn ppm, also Tausendstel davon.

== Multicast und UDP <kap-grundlagen-netz>

*UDP* verschickt einzelne Datagramme ohne Verbindung. Sie können verloren gehen, sich überholen oder doppelt ankommen, und niemand wiederholt sie. Für Ton in Echtzeit ist das die richtige Wahl: Ein Paket, das erst nach einer Wiederholung ankommt, käme ohnehin zu spät.

*Multicast* schickt ein Datagramm an eine *Gruppe*, eine Adresse zwischen `224.0.0.0` und `239.255.255.255`. Wer es haben will, tritt der Gruppe bei. Der Sender schickt jedes Paket genau einmal, egal ob zwei oder zwanzig Empfänger zuhören. Vergil benutzt Adressen aus `239.255.0.0/16`, dem Bereich für lokale Zwecke, und eine Reichweite (TTL) von 1. Die Pakete verlassen das lokale Netz also nicht.

#vorsicht[Über WLAN ist Multicast schlechter gestellt als gewöhnlicher Verkehr. Der Zugangspunkt schickt es meist mit niedriger Rate und wiederholt verlorene Rahmen nicht. Verluste kommen deshalb oft gebündelt vor. Genau dafür ist die verschränkte Parität gebaut (@kap-sender-fec). Wo es geht, sind Kabel die bessere Wahl.]

== Lockfreie Ringe <kap-grundlagen-ringe>

Zwischen zwei Threads, von denen einer nicht warten darf, übergibt Vergil Daten in *Ringpuffern mit genau einem Schreiber und genau einem Leser* (SPSC). Der Schreiber besitzt den Schreibzähler, der Leser den Lesezähler. Beide Zähler sind atomar und wachsen nur. Es gibt keinen Lock, und keiner von beiden wartet je auf den anderen: Ist der Ring voll oder leer, sagt der Aufruf das sofort.

Entscheidend ist die Reihenfolge der Speicherzugriffe. Der Schreiber legt erst die Daten ab und veröffentlicht dann den Zähler mit `memory_order_release`. Der Leser liest den Zähler mit `memory_order_acquire`. Sieht er den neuen Wert, sieht er garantiert auch die Daten davor (@kap-nebenlaeufigkeit-ringe).

#fragen(
  [Wie weit laufen zwei Soundkarten mit 20 ppm Unterschied in einer Stunde auseinander?],
  [Warum darf ein Audio-Callback keinen Speicher anfordern?],
  [Was lernt der integrale Anteil eines PI-Reglers?],
  [Warum ist eine Wiederholung verlorener Pakete, wie TCP sie macht, hier keine gute Idee?],
  [Warum beginnen alle Regler mit hoher Bandbreite?],
)
