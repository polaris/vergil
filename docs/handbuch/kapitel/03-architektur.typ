#import "../../vorlage.typ": *

= Architektur <kap-architektur>

Dieses Kapitel zeigt den Aufbau von oben: welche Programme es gibt, aus welchen Bibliotheken sie bestehen, welche Threads in ihnen laufen und in welchen Phasen ein Empfänger lebt.

== Vier Programme

#figure(
  table(
    columns: (auto, 1fr, auto),
    table.header[Programm][Aufgabe][läuft],
    [`vergil-sender`], [Nimmt Ton auf, stempelt und verschickt ihn. Gibt die Uhr vor.], [einmal je Strom],
    [`vergil-receiver`], [Sucht einen Sender, gleicht seine Uhr an, spielt synchron.], [in jedem Raum],
    [`vergil-ctl`], [Listet Geräte auf, stellt Lautstärken.], [bei Bedarf],
    [`vergil-calibrate`], [Misst Ausgabelatenzen mit einem Mikrofon.], [beim Einrichten],
  ),
  caption: [Die Programme.],
)

Sie teilen sich drei Multicast-Gruppen. Jede hat ein eigenes, kleines Protokoll (@kap-protokolle):

#figure(
  diagram(
    spacing: (16mm, 9mm),
    node-stroke: 0.7pt, node-inset: 6pt, node-corner-radius: 3pt, edge-stroke: 0.9pt,
    node((0, 1), align(center)[*`vergil-sender`*], name: <s>, width: 32mm, fill: hell(farbe.sender)),
    node((1, 0), align(center)[*Audio* \ #klein[`239.255.0.1:12345`]], name: <a>, width: 38mm, fill: hell(farbe.netz), shape: fletcher.shapes.pill),
    node((1, 1), align(center)[*Uhren* \ #klein[`239.255.0.2:12346`]], name: <u>, width: 38mm, fill: hell(farbe.uhr), shape: fletcher.shapes.pill),
    node((1, 2), align(center)[*Steuerung* \ #klein[`239.255.0.3:12347`]], name: <c>, width: 38mm, fill: hell(farbe.steuerung), shape: fletcher.shapes.pill),
    node((2, 0.5), align(center)[*`vergil-receiver`* \ #klein[in jedem Raum]], name: <r>, width: 34mm, fill: hell(farbe.empfang)),
    node((2, 1.7), align(center)[*`vergil-calibrate`*], name: <k>, width: 34mm, fill: hell(farbe.nutzer)),
    node((2, 2.5), align(center)[*`vergil-ctl`*], name: <t>, width: 34mm, fill: hell(farbe.nutzer)),
    edge(<s>, <a>, "-|>"),
    edge(<s>, <u>, "<|-|>"),
    edge(<s>, <c>, "<|-|>"),
    edge(<a>, <r>, "-|>"),
    edge(<u>, <r>, "<|-|>"),
    edge(<c>, <r>, "<|-|>"),
    edge(<c>, <t>, "<|-|>"),
    edge(<u>, <k>, "<|-|>"),
    edge(<c>, <k>, "<|-|>"),
  ),
  caption: [Programme und Gruppen. `vergil-calibrate` hört außerdem den Audiostrom mit; der Pfeil fehlt der Übersicht halber.],
) <abb-programme>

== Bibliotheken

#figure(
  diagram(
    spacing: (6mm, 9mm),
    node-stroke: 0.7pt, node-inset: 6pt, node-corner-radius: 3pt, edge-stroke: 0.7pt,
    node((0, 0), [`sender`], name: <s>, fill: hell(farbe.sender)),
    node((1, 0), [`receiver`], name: <r>, fill: hell(farbe.empfang)),
    node((2, 0), [`calibrate`], name: <k>, fill: hell(farbe.nutzer)),
    node((3, 0), [`ctl`], name: <t>, fill: hell(farbe.nutzer)),
    node((0, 1), [`streaming`], name: <st>, fill: hell(farbe.netz)),
    node((1, 1), [`clocksync`], name: <cs>, fill: hell(farbe.uhr)),
    node((3, 1), [`control`], name: <co>, fill: hell(farbe.steuerung)),
    node((2, 2), [`netint`], name: <n>, fill: hell(farbe.netz)),
    edge(<s>, <st>, "-|>"), edge(<s>, <cs>, "-|>"),
    edge(<r>, <st>, "-|>"), edge(<r>, <cs>, "-|>"), edge(<r>, <co>, "-|>"),
    edge(<k>, <cs>, "-|>"), edge(<k>, <co>, "-|>"),
    edge(<t>, <co>, "-|>"),
    edge(<cs>, <n>, "-|>"), edge(<co>, <n>, "-|>"),
  ),
  caption: [Abhängigkeiten, auf das Wesentliche gekürzt. Auch `sender` benutzt `control`, und `calibrate` benutzt `streaming`.],
)

`netint` kapselt, was je Betriebssystem anders ist: Schnittstellen aufzählen, einer Gruppe auf einer bestimmten Schnittstelle beitreten. `clocksync` weiß nichts von Audio, `streaming` nichts von Sockets. Viele Bausteine sind reine Header unter `include/`, weil sie im Audio-Callback laufen und der Compiler sie dort einsetzen soll.

Von außen kommen vier Bibliotheken: *Asio* für Sockets und Timer, *miniaudio* für den Zugriff auf Soundkarten, *CLI11* für Kommandozeile und Konfigurationsdateien, *Catch2* für die Tests.

== Threads <kap-architektur-threads>

#figure(
  table(
    columns: (auto, auto, 1fr, auto),
    table.header[Programm][Thread][Aufgabe][darf warten],
    table.cell(rowspan: 4)[Sender],
      [Audio], [Callback der Aufnahme: stempeln, in einen Ring legen], [nein],
      [Senden], [Ring leeren, Pakete und Parität verschicken], [kurz],
      [Uhren], [Sync verschicken, Anfragen beantworten], [ja],
      [Haupt], [Auf Signale warten, sich melden], [ja],
    table.cell(rowspan: 4)[Empfänger],
      [Audio], [Callback der Wiedergabe: regeln, resampeln], [nein],
      [Empfang], [Pakete ordnen, reparieren, in den Ring schreiben], [kurz],
      [Uhren], [Messen, Servo, Abbildung veröffentlichen], [ja],
      [Haupt], [Suche, Lautstärke, Statuszeile, Signale], [ja],
  ),
  caption: [Die Threads. Sende- und Empfangsthread bitten das Betriebssystem um Echtzeitpriorität. Den Audiothread startet miniaudio.],
) <tab-threads>

Die Aufteilung folgt einer Regel: *Nichts, was warten kann, liegt auf dem Weg des Tons.* Der Callback des Senders verschickt nicht selbst, weil ein Socket blockieren kann. Der Empfangsthread schreibt keine Statuszeile, weil ein Terminal blockieren kann. @kap-nebenlaeufigkeit beschreibt, wie die Threads Daten austauschen.

== Die Schleife des Hauptthreads

Der Empfänger verbringt sein Leben in Phasen: suchen, auf das erste Paket warten, spielen, wieder suchen. Alle laufen auf dem Hauptthread in einer Ereignisschleife. `ControlLoop` macht daraus einen einfachen Aufruf:

#auszug("include/control_loop.h", "    // Runs until a handler calls endPhase() or a SIGINT or SIGTERM arrives.", bis: "    void endPhase()", markiert: ("bool run()",))

Eine Phase startet ihre Operationen, ruft `run()` auf und bekommt die Kontrolle zurück, wenn ein Handler `endPhase()` ruft. Kommt ein Signal wie Strg+C, liefert `run()` `false`, und jede folgende Phase endet sofort. So braucht keine Phase eine eigene Behandlung von Signalen.

#auszug("include/control_loop.h", "    // Runs what is ready, without waiting.", bis: "        io_.poll();", davor: 0)

#vorsicht[Eine abgebrochene Operation ist nicht verschwunden. Ihr Handler läuft noch, nur mit einem Fehler. Zerstört man vorher, worauf er sich bezieht, greift er auf freien Speicher zu. Deshalb endet jede Phase mit `drain()`. Und es gibt eine zweite Falle: Ein Datagramm, das kurz vor dem Schließen des Sockets ankam, meldet sich *ohne* Fehler. Startet der Handler dann das nächste Lesen, schlägt es sofort fehl, und `drain()` dreht sich für immer. @kap-entscheidungen führt diesen Fund als F8.]

== Die Phasen eines Empfängers <kap-architektur-phasen>

#figure(
  diagram(
    spacing: (25mm, 12mm),
    node-stroke: 0.7pt, node-inset: 7pt, node-corner-radius: 3pt, edge-stroke: 0.8pt,
    node((0, 0), align(center)[*Suchen* \ #klein[`waitForSender`]], name: <a>, width: 30mm, fill: hell(farbe.steuerung)),
    node((1, 0), align(center)[*Format abwarten* \ #klein[`waitForFormat`]], name: <b>, width: 34mm, fill: hell(farbe.netz)),
    node((2, 0), align(center)[*Spielen* \ #klein[`PlaybackSession::run`]], name: <c>, width: 36mm, fill: hell(farbe.audio)),
    node((1, 1.2), [Ende], name: <e>, shape: fletcher.shapes.pill),
    edge(<a>, <b>, "-|>", klein[Meldung gehört]),
    edge(<b>, <c>, "-|>", klein[erstes Paket]),
    edge(<b>, <a>, "-|>", bend: 35deg, klein[5 s nichts]),
    edge(<c>, <a>, "-|>", bend: -38deg, klein[5 s Stille oder neues Format]),
    edge(<a>, <e>, "-|>"), edge(<b>, <e>, "-|>", klein[Strg+C]), edge(<c>, <e>, "-|>"),
  ),
  caption: [Die Phasen. Wegen dieses Kreises ist es egal, ob zuerst Sender oder Empfänger starten.],
) <abb-phasen>

#auszug("receiver/receiver.cpp", "    while (!loop.shuttingDown()) {", bis: "        const auto session = std::make_unique", markiert: ("findSource", "waitForFormat"))

Zwischen „Format abwarten“ und „Spielen“ liegt eine Grenze mit Absicht. Die Soundkarte wird erst geöffnet, wenn Abtastrate und Kanalzahl aus einem echten Paket bekannt sind.

== `PlaybackSession`: alles, was zu einem Strom gehört <kap-architektur-session>

#auszug("receiver/playback_session.h", "    StreamRing ring_;", bis: "    std::thread worker_;", markiert: ("AudioPlayer player_;",))

Ein Strom mit einem Format ist ein Objekt. Endet der Strom oder ändert sich das Format, wird es zerstört und ein neues angelegt. Es gibt also keinen Code, der einen laufenden Strom umbaut, und keinen Zustand, der vom vorigen übrig bleibt.

Die Reihenfolge der Mitglieder ist Teil des Entwurfs. C++ zerstört sie von unten nach oben. `player_` steht *nach* Ring, Statistik, Uhr und `playback_`, weil sein Callback sie alle benutzt: Er wird vor ihnen zerstört, und danach läuft kein Callback mehr.

#entscheidung(
  [Ein neues Objekt je Strom],
  lage: [Der Sender kann neu starten, die Abtastrate wechseln oder verschwinden. Soundkarte, Resampler und Filter sind dann falsch eingestellt.],
  optionen: [(a) Alle Teile im Betrieb umstellen. (b) Alles abbauen und neu aufbauen.],
  wahl: [(b). Der Aufbau dauert Bruchteile einer Sekunde, in der ohnehin nichts zu spielen ist. Ein Weg weniger, der falsch sein kann. Startet der Sender im selben Format neu, bleibt das Objekt bestehen; das erkennt schon der `StreamAssembler` an der Session.],
  beleg: [#ort("receiver/receiver.cpp", "const auto session = std::make_unique<PlaybackSession>")],
)

#fragen(
  [Warum verschickt der Audio-Callback des Senders die Pakete nicht selbst?],
  [Was unterscheidet `endPhase()` von einem Signal?],
  [Warum steht `player_` in `PlaybackSession` hinter `ring_` und `playback_`?],
  [Warum wird die Soundkarte erst nach dem ersten Paket geöffnet?],
)
