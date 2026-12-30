#import "../../vorlage.typ": *

= Überblick <kap-ueberblick>

Dieses Handbuch beschreibt Vergil als Ganzes: welche Teile es gibt, wie sie zusammenspielen, nach welchen Verfahren sie arbeiten und warum sie so gebaut sind. Es ist nach Themen gegliedert und zitiert den Code direkt aus dem Repository. Die Auszüge werden beim Übersetzen des Handbuchs aus den Quelldateien gelesen, die Zeilennummern stimmen also immer mit dem Stand überein, aus dem das PDF entstand.

Neben dem Handbuch gibt es eine geführte Tour durch Code und Konfiguration (`docs/tour/tour.typ`). Sie folgt einem Paket vom Mikrofon bis zum Lautsprecher, Station für Station. Wer das Projekt zum ersten Mal sieht, liest am besten dieses Kapitel, macht dann die Tour und danach die Kapitel, die ihn interessieren. Wer Vergil nur betreiben will, springt zu @kap-betrieb.

== Worum es geht

Vergil überträgt Ton in einem lokalen Netz. Ein *Sender* nimmt ihn an einem Audioeingang auf und schickt ihn als UDP-Multicast ins Netz. Beliebig viele *Empfänger* spielen ihn ab, und zwar alle im selben Augenblick. Mit ein paar Raspberry Pis und Lautsprechern wird daraus eine Anlage für mehrere Räume.

Das Übertragen ist der leichte Teil. Schwierig ist der *selbe Augenblick*. Jeder Rechner hat eine eigene Uhr und jede Soundkarte einen eigenen Quarz, und keine zwei davon laufen gleich schnell. Weichen zwei Soundkarten um 50 ppm voneinander ab, einen ganz gewöhnlichen Wert, dann sind sie nach einer Minute 3 ms und nach einer Stunde 180 ms auseinander. Einmal gleichzeitig zu starten genügt also nicht. Vergil gleicht ununterbrochen drei Uhren an: die der Aufnahme, die der Rechner und die jeder einzelnen Wiedergabe.

#erklaeren[Vergil spielt denselben Ton in mehreren Räumen gleichzeitig. Der Sender schreibt auf jedes Paket, wann es zu hören sein soll. Jeder Empfänger stellt seine Uhr laufend nach der des Senders und dehnt oder staucht den Ton unhörbar, um höchstens ein halbes Prozent, sodass jeder Abtastwert den Lautsprecher genau zu seinem Zeitpunkt verlässt. Gehen Pakete verloren, berechnet der Empfänger sie aus Paritätspaketen neu. Alles läuft über gewöhnliches Ethernet oder WLAN, ohne besondere Hardware.]

== Was Vergil kann

- *Synchrone Wiedergabe.* Jedes Paket trägt den Zeitpunkt, zu dem es zu hören sein soll. Auf einem ruhigen Rechner liegen zwei Empfänger im Test meist einige zehn Mikrosekunden auseinander, gemessen ohne echte Soundkarten (@kap-werkzeuge-messungen).
- *Verluste reparieren.* Nach je vier Paketen schickt der Sender ein Paritätspaket. Ein verlorenes Paket oder zwei aufeinanderfolgende lassen sich daraus zurückrechnen, ohne nachzufragen (@kap-empfang-reparatur).
- *Unordnung aushalten.* Vertauschte Pakete werden sortiert, doppelte verworfen, fehlende durch Stille derselben Länge ersetzt.
- *Selbst finden.* Sender und Empfänger melden sich im Netz. Ein Empfänger braucht im einfachsten Fall keine einzige Einstellung (@kap-steuerung).
- *Lautstärke je Raum.* `vergil-ctl` listet alle Geräte und stellt ihre Lautstärke.
- *Einmessen.* `vergil-calibrate` misst mit einem Mikrofon, wie viel Verzögerung ein Gerät hinzufügt, und zeigt, wie weit die Räume auseinanderliegen (@kap-kalibrierung).
- *Als Dienst laufen.* Es gibt systemd-Units und kommentierte Konfigurationsdateien (@kap-betrieb).
- *Drei Betriebssysteme.* Der Code ist für macOS, Linux und Windows geschrieben. Die CI baut und testet ihn auf allen dreien (@kap-werkzeuge-ci).

Was Vergil nicht kann, steht in @kap-ausblick: Es verschlüsselt nichts, es komprimiert nichts, und es ist mit 100 ms Verzögerung nicht für Live-Musiker gedacht, die sich selbst hören wollen.

== Ein Paket auf einen Blick <kap-ueberblick-paket>

#figure(
  diagram(
    spacing: (9mm, 7mm),
    node-stroke: 0.7pt,
    node-inset: 6pt,
    node-corner-radius: 3pt,
    edge-stroke: 0.9pt,
    node((0, 0), align(center)[*Aufnahme* \ #klein[240 Frames alle 5 ms]], name: <cap>, width: 38mm, fill: hell(farbe.audio)),
    node((0, 1), align(center)[*Zeitfilter* \ #klein[glättet die Callback-Zeiten]], name: <tf>, width: 38mm, fill: hell(farbe.sender)),
    node((0, 2), align(center)[*Stempel* \ #klein[`t` = Aufnahme + 100 ms]], name: <st>, width: 38mm, fill: hell(farbe.sender)),
    node((0, 3), align(center)[*Sendethread* \ #klein[Paket, ab und zu Parität]], name: <tx>, width: 38mm, fill: hell(farbe.sender)),
    node((2, 3), align(center)[*`StreamAssembler`* \ #klein[ordnen, reparieren, füllen]], name: <as>, width: 38mm, fill: hell(farbe.empfang)),
    node((2, 2), align(center)[*Ring und Zeitachse* \ #klein[Position ↔ Zeitpunkt]], name: <ring>, width: 38mm, fill: hell(farbe.empfang)),
    node((2, 1), align(center)[*Regelkreis* \ #klein[Abweichung → Verhältnis]], name: <rl>, width: 38mm, fill: hell(farbe.audio)),
    node((2, 0), align(center)[*Resampler* \ #klein[und Lautstärke]], name: <rs>, width: 38mm, fill: hell(farbe.audio)),
    node((1, 1), align(center)[*Uhrenabgleich* \ #klein[Master ↔ Slave]], name: <cs>, width: 30mm, fill: hell(farbe.uhr)),
    edge(<cap>, <tf>, "-|>"),
    edge(<tf>, <st>, "-|>"),
    edge(<st>, <tx>, "-|>"),
    edge(<tx>, <as>, "-|>", stroke: 1.2pt + farbe.netz, klein[Multicast `239.255.0.1`]),
    edge(<as>, <ring>, "-|>"),
    edge(<ring>, <rl>, "-|>"),
    edge(<rl>, <rs>, "-|>"),
    edge(<cs>, <rl>, "-|>", stroke: 0.9pt + farbe.uhr),
    edge(<cs>, <st>, "--", stroke: 0.9pt + farbe.uhr),
  ),
  caption: [Der Weg eines Pakets. Links der Sender, rechts ein Empfänger. Farben im ganzen Handbuch: Sender blau, Empfang grün, Audio ocker, Uhren violett, Netz orange, Steuerung türkis.],
) <abb-ueberblick>

+ Der Audiotreiber des Senders liefert alle 5 ms 240 Frames.
+ Ein Zeitfilter macht aus den zittrigen Zeitpunkten dieser Aufrufe eine glatte Linie. Daraus ergibt sich, wann der Block in Wahrheit fertig war.
+ Das Paket bekommt einen *Präsentationszeitpunkt* `t`: Aufnahmezeit plus eine feste Latenz, voreingestellt 100 ms. Er gilt für alle Empfänger gleich.
+ Ein eigener Thread schickt das Paket an die Multicast-Gruppe. Nach jeder Vierergruppe folgt ein Paritätspaket.
+ Der Empfänger bringt die Pakete in Ordnung und schreibt ihre Frames in einen Ringpuffer. Zu jedem Paket merkt er sich, an welcher Position des Rings welcher Zeitpunkt liegt.
+ Bei jedem Audio-Callback fragt der Empfänger: Welcher Frame müsste jetzt aus dem Lautsprecher kommen, und welcher käme als Nächstes? Aus der Differenz berechnet ein Regelkreis, wie schnell der Resampler lesen soll.
+ Der Resampler erzeugt die Ausgabe, die Lautstärke wird angewendet, der Ton erklingt.

Die Frage im sechsten Schritt lässt sich nur beantworten, wenn der Empfänger die Uhr des Senders kennt. Dafür tauschen beide achtmal je Sekunde Nachrichten aus (@kap-uhren).

#merke[Der Sender sagt nicht „spiel das jetzt“, sondern „das soll um 12:00:00,100 zu hören sein“. Alles andere in Vergil dient dazu, dass jeder Empfänger dieses Versprechen halten kann.]

== Ein Beispiel

Ein Rechner im Arbeitszimmer sendet, was an seinem Eingang anliegt. In Küche und Bad steht je ein Raspberry Pi:

```console
arbeitszimmer$ vergil-sender --name studio
kueche$        vergil-receiver --name kueche
bad$           vergil-receiver --name bad --outputDevice "USB Audio"
```

Mehr ist nicht nötig. Die Empfänger hören den Sender, erfahren von ihm Gruppen, Abtastrate und Kanalzahl und beginnen zu spielen. Von jedem Rechner im Netz aus lässt sich die Anlage bedienen:

```console
$ vergil-ctl list
senders:
  studio                2 ch @ 48000 Hz, latency 100.0 ms, audio 239.255.0.1:12345, …
receivers:
  bad                   volume 100, output latency 0.0 ms, playing studio
  kueche                volume 100, output latency 0.0 ms, playing studio
$ vergil-ctl volume bad 40
bad: volume 40
```

== Wo was liegt <kap-ueberblick-repo>

#block(breakable: false)[
```
vergil/
├── sender/            Programm vergil-sender: Aufnahme, Stempel, Senden
├── receiver/          Programm vergil-receiver: Suche, Empfang, Wiedergabe
├── ctl/               Programm vergil-ctl: auflisten, Lautstärke
├── calibrate/         Programm vergil-calibrate und seine Auswertung
├── streaming/         Paketformat, Parität, StreamAssembler
├── clocksync/         Uhrenabgleich: Nachrichten, Servo, Zeitstempel
├── control/           Steuerkanal: Meldungen, Lautstärkebefehle
├── netint/            Netzwerkschnittstellen und Multicast-Sockets
├── include/           gemeinsame Header: Ringe, Filter, Resampler, …
├── tests/             Unit-Tests mit Catch2
├── tools/             Smoke-Test, Auswertung, clang-tidy-Bericht
├── packaging/         systemd-Units und Konfigurationsdateien
├── docs/              dieses Handbuch und die Tour
├── dll/, clocksync-demo/, netint-demo/    kleine Versuchsprogramme
└── .github/workflows/ci.yml               CI: Linux, macOS, Windows
```
]

Was sich ohne Netz und ohne Soundkarte prüfen lässt, liegt in Klassen, die weder Sockets noch Uhren besitzen. `StreamAssembler`, `RateLoop`, `TimeFilter`, `Servo` und `Resampler` bekommen Zeiten und Daten als Argumente. Das ist der Grund, warum die Tests die schwierigen Fälle erreichen (@kap-werkzeuge-tests).

== Begriffe <kap-ueberblick-begriffe>

#figure(
  table(
    columns: (auto, 1fr),
    table.header[Begriff][Bedeutung],
    [Frame], [Ein Abtastwert je Kanal, zum selben Zeitpunkt. Bei Stereo mit 16 Bit sind das 4 Bytes.],
    [Periode, Callback], [Die Soundkarte arbeitet in Blöcken. Für jeden Block, hier 240 Frames, ruft der Treiber eine Funktion auf.],
    [Präsentationszeitpunkt `t`], [Wann der erste Frame eines Pakets den Lautsprecher verlassen soll, in Masterzeit.],
    [Masterzeit], [Die Uhr des Senders. Alle Zeitpunkte im Strom beziehen sich auf sie.],
    [Latenz `L`], [Zeit von der Aufnahme bis zum Lautsprecher, für alle Empfänger gleich. Voreinstellung 100 ms.],
    [Ausgabelatenz], [Zeit vom Audio-Callback bis zum Schall. Sie hängt vom Gerät ab und muss gemessen werden.],
    [Offset, Skew], [Um wie viel zwei Uhren auseinanderliegen, und wie schnell sich das ändert.],
    [ppm], [Teile pro Million. 1 ppm sind 3,6 ms je Stunde.],
    [Servo], [Der Regler, der aus einzelnen Messungen die Beziehung zwischen zwei Uhren schätzt.],
    [DLL], [Delay-Locked Loop. Hier: das Zeitfilter, das Callback-Zeiten glättet.],
    [Resampler], [Rechnet Ton von einer Abtastrate in eine andere um, bei Vergil mit laufend veränderlichem Verhältnis.],
    [Parität], [Das bitweise XOR mehrerer Pakete. Fehlt eines davon, ergibt es sich aus den übrigen.],
    [Session], [Eine Zahl, die einen Lauf des Senders kennzeichnet. Ändert sie sich, beginnt eine neue Zeitachse.],
  ),
  caption: [Begriffe, die im ganzen Handbuch vorkommen.],
)

== Wie dieses Handbuch aufgebaut ist

@kap-grundlagen erklärt, was man über Ton, Uhren und Regelkreise wissen muss. @kap-architektur zeigt Programme, Threads und Objekte, @kap-protokolle die drei Protokolle. Die Kapitel 5 bis 8 folgen dem Ton: Uhren, Sender, Empfang, Wiedergabe. @kap-nebenlaeufigkeit erklärt, warum dabei nirgends im Audiopfad ein Lock vorkommt. Die Kapitel 10 bis 12 handeln vom Betrieb: Steuerung, Kalibrierung, Dienste und Fehlersuche. @kap-werkzeuge beschreibt Build, Tests und Messungen, @kap-entscheidungen sammelt Entscheidungen und Funde, @kap-ausblick nennt Grenzen und nächste Schritte.

Jedes Kapitel endet mit Verständnisfragen. Die Antworten stehen in @kap-antworten. Kästen heben drei Arten von Aussagen hervor: *Merke* für den Kern eines Abschnitts, *Vorsicht* für Stellen, an denen man leicht falsch liegt, und *Zum Erklären* für eine Formulierung, die sich so im Gespräch verwenden lässt. Kästen mit dem Titel *Entscheidung* beschreiben eine Entwurfsentscheidung: die Lage, die Möglichkeiten, die Wahl und wo sie zu sehen ist.

#fragen(
  [Warum genügt es nicht, alle Empfänger gleichzeitig zu starten?],
  [Was bedeutet der Zeitstempel in einem Paket, und auf welche Uhr bezieht er sich?],
  [Welche drei Uhren gleicht Vergil an?],
  [Wozu braucht ein Empfänger die Ausgabelatenz, wenn er doch die Uhr des Senders kennt?],
)
