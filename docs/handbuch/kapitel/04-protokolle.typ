#import "../../vorlage.typ": *

= Die Protokolle <kap-protokolle>

Vergil spricht drei kleine Protokolle, jedes auf seiner eigenen Multicast-Gruppe. Allen gemeinsam ist der Anfang: vier Bytes Kennung, ein Byte Version, ein Byte Typ. Mehrbytige Zahlen stehen in Netzwerkreihenfolge (Big Endian).

#figure(
  table(
    columns: (auto, auto, auto, auto, 1fr),
    table.header[Protokoll][Kennung][Version][Gruppe][Nachrichten],
    [Audio], [`PAUD`], [3], [`239.255.0.1:12345`], [Audio, Parität],
    [Uhren], [`PUMA`], [1], [`239.255.0.2:12346`], [Sync, DelayReq, DelayResp],
    [Steuerung], [`VCTL`], [1], [`239.255.0.3:12347`], [SenderAnnounce, ReceiverAnnounce, SetLevel],
  ),
  caption: [Die drei Protokolle.],
)

== Audiopakete <kap-protokolle-audio>

#figure(
  kind: image,
  paket(
    ([`magic` „PAUD“], 4, farbe.nutzer),
    ([`version` 3], 1, farbe.nutzer), ([`type`], 1, farbe.netz), ([`sample`], 1, farbe.audio), ([`channels`], 1, farbe.audio),
    ([`session`], 4, farbe.sender),
    ([`seq`], 4, farbe.sender),
    ([`frames`], 4, farbe.audio),
    ([`sampleRate`], 4, farbe.audio),
    ([`t`: Präsentationszeitpunkt in ns, Masterzeit], 8, farbe.uhr),
    ([`group`], 1, farbe.netz), ([`stride`], 1, farbe.netz), ([frei], 2, farbe.nutzer),
  ),
  caption: [Der Kopf eines Audiopakets, 36 Bytes. Danach folgen die Abtastwerte, verschränkt und in Little Endian. Links der Versatz.],
) <abb-kopf>

- *`session`* ist eine Zufallszahl je Lauf des Senders. An ihr erkennt ein Empfänger einen Neustart und einen fremden Sender auf derselben Gruppe.
- *`seq`* zählt die Pakete. Lücken zeigen Verluste. Der Zähler läuft auch weiter, wenn der Sender selbst ein Paket verwerfen muss, damit der Empfänger die Lücke sieht.
- *`t`* ist die wichtigste Zahl: wann der erste Frame zu hören sein soll. Ein Paket mit 240 Frames bei 48 kHz deckt die folgenden 5 ms ab.
- *`sample`, `channels`, `sampleRate`* stehen in *jedem* Paket. Der Empfänger kann damit an jeder Stelle einsteigen.
- *`group` und `stride`* sind nur in Paritätspaketen gesetzt.

Der Empfänger prüft alles, bevor er etwas davon benutzt:

#auszug("streaming/audio_packet.cpp", "std::optional<AudioPacketHeader> decodeAudioPacketHeader(")

#entscheidung(
  [Das Format in jedem Paket],
  lage: [In Version 2 stand die Abtastrate nicht im Paket. Jeder Empfänger brauchte sie als Option, und eine falsche Angabe verstimmte den Ton.],
  optionen: [(a) Das Format nur über den Steuerkanal melden. (b) Ab und zu ein Formatpaket schicken. (c) Es in jedes Paket schreiben.],
  wahl: [(c). Es kostet 6 Bytes auf 960, und es gibt keinen Zustand, der veralten kann. Ein Empfänger, der die Meldungen nicht hört, funktioniert trotzdem. Der Preis war ein Bruch des Formats: Version 3 versteht Version 2 nicht, sagt das aber deutlich.],
  beleg: [#ort("include/audio_packet.h", "struct StreamFormat {"), #ort("receiver/format_probe.cpp", "A sender with protocol version")],
)

== Paritätspakete <kap-protokolle-paritaet>

Ein Paritätspaket sieht aus wie ein Audiopaket mit `type` = 2. Seine Nutzlast ist das XOR der Nutzlasten seiner Gruppe, sein `t` das XOR ihrer Zeitstempel. `seq` nennt das *erste* Paket der Gruppe, `group` die Anzahl und `stride` den Abstand. Mit `seq` = 100, `group` = 4 und `stride` = 2 sind das die Pakete 100, 102, 104 und 106.

Damit beschreibt sich ein Paritätspaket vollständig selbst. Der Empfänger braucht keine Einstellung für die Fehlerkorrektur, und der Sender kann sie jederzeit anders wählen. Wie sie entsteht, steht in @kap-sender-fec, wie der Empfänger sie nutzt, in @kap-empfang-reparatur.

== Uhrennachrichten <kap-protokolle-uhren>

#figure(
  kind: image,
  paket(
    ([`magic` „PUMA“], 4, farbe.nutzer),
    ([`version` 1], 1, farbe.nutzer), ([`type`], 1, farbe.uhr), ([`domain`], 1, farbe.uhr), ([`flags`], 1, farbe.nutzer),
    ([`nodeId`: wer schickt], 8, farbe.uhr),
    ([`targetId`: für wen eine Antwort ist], 8, farbe.uhr),
    ([`seq`], 4, farbe.uhr),
    ([`refSeq`: worauf geantwortet wird], 4, farbe.uhr),
    ([`t`: Zeitstempel in ns], 8, farbe.uhr),
  ),
  caption: [Eine Uhrennachricht, 40 Bytes, für alle drei Typen gleich.],
)

Alle Nachrichten gehen an die Gruppe, auch Antworten. `targetId` und `refSeq` sagen, welcher Slave und welche Anfrage gemeint sind. `nodeId` ist je Lauf zufällig. Daran erkennt ein Knoten seine eigenen Nachrichten, die ihm Multicast zurückliefert. Die Bedeutung von `t` hängt vom Typ ab und ist Thema von @kap-uhren.

== Steuernachrichten <kap-protokolle-steuerung>

Steuernachrichten sind verschieden lang. Auf acht Bytes Kopf folgen die Felder in fester Reihenfolge, Texte mit einem Längenbyte davor:

#figure(
  table(
    columns: (auto, 1fr, auto),
    table.header[Nachricht][Felder][von],
    [`SenderAnnounce`], [Kennung des Laufs, Audio- und Uhrengruppe mit Port, Abtastrate, Kanäle, Latenz, Name], [Sender, jede Sekunde],
    [`ReceiverAnnounce`], [Zustand, Lautstärke, stumm, Ausgabelatenz, Name, Name des gespielten Senders], [Empfänger, jede Sekunde und nach Änderungen],
    [`SetLevel`], [Merker, was gesetzt wird, Lautstärke, stumm, Name des Ziels], [`vergil-ctl`, `vergil-calibrate`],
  ),
  caption: [Die drei Steuernachrichten.],
)

Im Code ist eine Nachricht ein `std::variant` der drei Strukturen. Der Typ auf der Leitung ist der Index im Variant plus eins:

#auszug("include/control_message.h", "using Message = std::variant<", zeilen: 1)

Namen landen auf fremden Terminals. Darum nimmt `validName` nur 1 bis 63 Bytes ohne Steuerzeichen an, beim Senden wie beim Empfangen. Eine Nachricht mit einer Escape-Sequenz im Namen wird verworfen.

== Verträglichkeit <kap-protokolle-versionen>

Die Protokolle gehen verschieden mit neuen Versionen um:

- *Audio und Uhren* sind streng. Eine unbekannte Version wird abgelehnt, denn halb verstandener Ton ist schlimmer als keiner. Hört ein Empfänger einen Sender mit anderer Version, meldet er beide Nummern und bittet, den älteren zu aktualisieren.
- *Die Steuerung* erlaubt Zuwachs am Ende. Bytes nach dem letzten bekannten Feld werden ignoriert. Spätere Versionen können Felder anhängen, ohne ältere Programme auszusperren.

#merke[Jede der drei Kennungen wird vor allem anderen geprüft. Fremde Datagramme, die zufällig auf derselben Gruppe landen, richten keinen Schaden an. Sie werden verworfen.]

#fragen(
  [Woran erkennt ein Empfänger, dass der Sender neu gestartet wurde?],
  [Warum steht das Format in jedem Paket und nicht nur in der Meldung des Senders?],
  [Welche Pakete gehören zu einem Paritätspaket mit `seq` = 40, `group` = 3 und `stride` = 5?],
  [Warum gehen die Antworten des Masters an die ganze Gruppe?],
  [Warum darf ein Name keine Steuerzeichen enthalten?],
)
