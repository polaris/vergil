#import "../../vorlage.typ": *

= Empfang und Fehlerkorrektur <kap-empfang>

Zwischen dem Netz und dem Ring steht der `StreamAssembler`. Er bekommt Datagramme in der Reihenfolge, in der sie zufällig ankommen, und macht daraus eine lückenlose Folge von Frames. Er ist das Bauteil mit den meisten Sonderfällen, und deshalb hat er weder einen Socket noch eine Uhr: Die Ankunftszeit wird ihm übergeben. Jeder Sonderfall lässt sich so in einem Test nachstellen.

== Warum Lücken gefüllt werden müssen <kap-empfang-position>

Der Audiothread kennt nur *Positionen* im Ring. Zu jedem Paket erfährt er: Der Frame an Position `k` ist zum Zeitpunkt `t` fällig. Fehlt ein Paket und man ließe es einfach weg, rückten alle folgenden Frames um 5 ms nach vorn. Jeder käme zu früh.

#merke[Ein verlorenes Paket wird immer durch genau gleich viele Frames ersetzt, entweder durch die reparierten oder durch Stille. So bleibt die Zuordnung zwischen Position und Zeitpunkt erhalten, und ein Verlust ist ein kurzer Aussetzer statt eines Zeitsprungs.]

== Erst prüfen, dann einordnen

Jedes Datagramm durchläuft dieselben Schritte. Wer nicht weiterkommt, wird gezählt:

#figure(
  table(
    columns: (auto, 1fr, auto),
    table.header[Prüfung][sonst][Zähler],
    [Länge reicht für den Kopf], [verwerfen], [`runt packets`],
    [Kennung, Version und Werte gültig], [verwerfen], [`bad headers`],
    [gehört zur laufenden Session], [verwerfen; nach 200 ms Ruhe der alten Session die neue annehmen], [`foreign packets`, `session changes`],
    [Format wie bisher], [der `PlaybackSession` melden, die sich neu aufbaut], [],
    [Aufwärmen vorbei], [die ersten zehn Pakete verwerfen], [],
    [Nutzlast so groß wie angekündigt], [verwerfen, gilt als verloren], [`size mismatches`],
    [Nummer noch nicht dran gewesen], [verwerfen], [`duplicates`, `late packets`],
    [Lücke kleiner als 64 Pakete], [neu beginnen], [`resyncs`],
  ),
  caption: [Der Weg durch `onDatagram`. Die Zähler erscheinen am Ende des Programms und verdichtet in der Statuszeile.],
) <tab-pruefungen>

Das Aufwärmen hat einen einfachen Grund: Zwischen dem Beitritt zur Gruppe und dem ersten Lesen haben sich Pakete im Socket gestaut. Sie kommen alle auf einmal und sagen nichts über das Netz aus.

Die Regel mit den 200 ms löst zwei Fälle auf einmal. Sendet ein *zweiter* Sender auf derselben Gruppe, wird er ignoriert, solange der erste zu hören ist. Startet *derselbe* Sender neu, verstummt die alte Session, und nach 200 ms übernimmt die neue.

== Warten oder aufgeben <kap-empfang-geduld>

Fehlt ein Paket, gibt es zwei Möglichkeiten. Kommt es noch, weil es nur überholt wurde? Oder ist es verloren? Vergil hat Zeit, darüber nachzudenken, denn Pakete treffen lange vor ihrem Termin ein. Alles, was hinter der Lücke liegt, wird so lange zurückgehalten.

#auszug("streaming/stream_assembler.cpp", "void StreamAssembler::release(", davor: 2, markiert: ("deliver(slot(expected_));", "conceal();"))

Aufgegeben wird nach dieser Regel:

#auszug("streaming/stream_assembler.cpp", "bool StreamAssembler::outOfPatience(", davor: 1, markiert: ("lowWaterFrames", "patience_)", "kReorderTime"))

+ *Der Ring läuft leer.* Dann hilft kein Warten mehr, es muss etwas hinein.
+ Sonst müssen *beide* Bedingungen gelten: Genügend spätere Pakete sind da, *und* seit der Lücke sind 20 ms vergangen.

#vorsicht[Warum nicht nur zählen? Pakete kommen in Schüben. Nach einer kurzen Pause im Netz treffen zehn innerhalb einer Millisekunde ein. Wer nur zählt, hält ein Paket für verloren, das einen Augenblick später kommt. Genau dieser Fehler war in einer Zwischenfassung enthalten und fiel erst im Versuch mit künstlichem Netzzittern auf (@kap-entscheidungen, F3).]

Ohne Parität genügen vier spätere Pakete. Mit Parität wartet der Assembler so viele Pakete, wie eine Reparatur brauchen kann, also `group` × `stride` + 2. Das erste Paritätspaket teilt ihm die Zahl mit.

== Reparieren <kap-empfang-reparatur>

Ein Paritätspaket wird aufgehoben, bis es nutzt oder überflüssig ist. Bei jedem neuen Paket sieht der Assembler nach, ob einer Gruppe nur noch *eines* fehlt. Dann rechnet er es aus:

#auszug("streaming/stream_assembler.cpp", "    std::uint64_t t = header.t;", bis: "    hold(rebuilt, parity.payload, now);", markiert: ("t ^= slot(seq).t;", "streaming::xorInto"))

Bemerkenswert ist, was *nicht* da ist: keine Unterscheidung zwischen empfangenen und reparierten Paketen. Ein repariertes Paket kommt mit `hold` in dasselbe Fenster und wird später genauso ausgeliefert. Auch sein Zeitstempel ist wiederhergestellt, denn auch die Zeiten wurden mit XOR verknüpft.

Damit das geht, merkt sich der Assembler die letzten 64 Pakete, auch die schon ausgelieferten. Eine Gruppe umfasst höchstens 48 Pakete, sie passt also immer hinein. Eine statische Prüfung beim Übersetzen stellt das sicher.

== In den Ring

#auszug("streaming/stream_assembler.cpp", "void StreamAssembler::deliver(", markiert: ("ring_.write(", "reports_.push("))

Zu jedem Paket gehen zwei Dinge an den Audiothread: die Frames in den Ring und ein `NetReport` in eine zweite, kleine Schlange. Der Report sagt: Position `k` ist zum Zeitpunkt `t` fällig. Aus diesen Punkten baut der Audiothread seine Zeitachse (@kap-wiedergabe-zeitachse).

Passt ein Paket nicht in den Ring, stimmen die folgenden Positionen nicht mehr. Dann trägt der nächste Report das Kennzeichen `restart`: Vergiss die alte Zeitachse, und wirf weg, was vor Position `k` noch im Ring liegt. Für diese Frames gibt es keinen Zeitpunkt mehr. Dasselbe geschieht, wenn der Sender eine neue Session beginnt.

== Ein Fehler, der lange unbemerkt blieb

Die erste Fassung verglich Sequenznummern als vorzeichenlose Zahlen. Kam ein Paket verspätet an, wurde aus „eines zu alt“ eine Lücke von über vier Milliarden Paketen. Der Empfänger baute daraufhin alles neu auf. Ein einziges vertauschtes oder doppeltes Paket genügte.

#auszug("streaming/stream_assembler.cpp", "// How far `a` lies ahead of `b`; sequence numbers wrap.", bis: "}")

Heute rechnet jede Stelle mit dieser Funktion. Die Differenz wird als Zahl *mit* Vorzeichen gelesen. „Zu alt“ ist dann negativ, und auch der Überlauf des Zählers stört nicht.

#entscheidung(
  [Zurückhalten statt sofort ersetzen],
  lage: [Ein Paket fehlt, das nächste ist schon da.],
  optionen: [(a) Sofort Stille einsetzen und ein verspätetes Paket verwerfen. (b) Die Lücke im Ring offen lassen und nachträglich füllen. (c) Alles Spätere zurückhalten, bis sich die Lücke klärt.],
  wahl: [(c). Bei (a) wird jede Vertauschung hörbar, obwohl das Paket da ist. Bei (b) müsste der Schreiber Stellen ändern, die der Leser schon lesen darf, und der Ring wäre nicht mehr lockfrei. (c) kostet nur Zeit, und die ist in der Latenz vorgesehen.],
  beleg: [#ort("streaming/stream_assembler.cpp", "void StreamAssembler::release("), #ort("include/stream_assembler.h", "kReorderTime = ")],
)

#fragen(
  [Was geschähe, wenn ein verlorenes Paket einfach ausgelassen würde?],
  [Warum müssen Anzahl *und* Zeit überschritten sein, bevor ein Paket als verloren gilt?],
  [Woran erkennt der Assembler, ob ein verspätetes Paket ein Duplikat ist?],
  [Wie kommt ein repariertes Paket zu seinem Zeitstempel?],
  [Was tut ein Empfänger, wenn ein zweiter Sender dieselbe Gruppe benutzt?],
)
