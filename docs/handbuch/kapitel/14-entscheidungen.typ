#import "../../vorlage.typ": *

// The two long tables may continue on the next page.
#show figure.where(kind: table): set block(breakable: true)

= Entscheidungen und Funde <kap-entscheidungen>

Dieses Kapitel sammelt, was sonst über das Handbuch verstreut ist: welche Entscheidungen den Entwurf prägen und welche Fehler unterwegs auftauchten. Die zweite Liste ist mindestens ebenso lehrreich.

== Entscheidungen <kap-entscheidungen-liste>

#figure(
  table(
    columns: (auto, 1.2fr, 1.4fr, auto),
    table.header[Nr.][Entscheidung][Grund][Kapitel],
    table.cell(colspan: 4, text(weight: "bold")[Synchronität]),
    [E1], [Jedes Paket nennt den Zeitpunkt, zu dem es zu hören sein soll.], [Alle Empfänger zielen auf dasselbe, ohne voneinander zu wissen.], [1, 6],
    [E2], [Auf den Zeitpunkt regeln, nicht auf den Füllstand.], [Ein halb voller Puffer sagt nichts darüber, wann etwas erklingt.], [8],
    [E3], [Eigener Uhrenabgleich.], [Keine Rechte, keine Einrichtung, drei Betriebssysteme.], [5],
    [E4], [Große Fehler neu ausrichten, kleine regeln.], [Mit 0,5 % dauern 5 ms schon eine Sekunde.], [8],
    [E5], [Ausgabelatenz mit dem Mikrofon messen.], [Der Treiber kennt nur einen Teil des Weges.], [11],
    table.cell(colspan: 4, text(weight: "bold")[Netz]),
    [E6], [Verschränkte Parität statt Nachfordern.], [Kein Rückkanal, 25 % statt 100 % Mehrverkehr, hilft gegen kurze Bündel.], [6],
    [E7], [Pakete hinter einer Lücke zurückhalten.], [Die Latenz gibt die Zeit dafür her.], [7],
    [E8], [Das Tonformat steht in jedem Paket.], [Kein Zustand, der veralten kann.], [4],
    [E9], [Unkomprimierter Ton.], [2 Mbit/s sind im lokalen Netz wenig; kein Codec, keine zusätzliche Verzögerung.], [2],
    [E10], [Suche und Steuerung über eigene Multicast-Meldungen.], [Multicast muss ohnehin funktionieren.], [10],
    [E11], [Keine Anmeldung.], [Für Heimnetze gedacht; der Schaden ist begrenzt. Bewusst offen (@kap-ausblick).], [10],
    table.cell(colspan: 4, text(weight: "bold")[Aufbau]),
    [E12], [Kein Lock und keine Speicheranforderung im Audiothread.], [Eine verpasste Frist ist hörbar.], [9],
    [E13], [Ein neues Objekt je Strom.], [Kein Umbau im Betrieb, kein Rest vom vorigen.], [3],
    [E14], [Kernlogik ohne Socket und ohne Uhr.], [Seltene Fälle lassen sich im Test herstellen.], [7, 13],
    [E15], [Dienste mit eigenem Kurzzeit-Benutzer, direkt auf ALSA.], [Wenig Rechte; keine Abhängigkeit von einer Desktop-Sitzung.], [12],
    [E16], [Unbekannte Einstellungen sind Fehler.], [Ein Tippfehler soll sofort auffallen.], [12],
    [E17], [Der Smoke-Test läuft nicht in der CI.], [Zufällige Fehlschläge ignoriert bald jeder.], [13],
  ),
  caption: [Die Entscheidungen im Überblick.],
) <tab-entscheidungen>

== Funde <kap-entscheidungen-funde>

#figure(
  table(
    columns: (auto, 1.5fr, 1.3fr, auto),
    table.header[Nr.][Fund][Lösung][Stand],
    [F1], [Ein vertauschtes oder doppeltes Paket galt als Lücke von vier Milliarden und warf den Empfänger aus dem Takt.], [Abstände mit Vorzeichen rechnen; `StreamAssembler`.], [behoben],
    [F2], [Bis die Uhr bekannt war, lief der Ring voll. Gespeichert blieben die *ältesten* Frames, gebraucht wurden die neuesten.], [Ohne Uhr die ältesten verwerfen und Platz halten.], [behoben],
    [F3], [Nach einer Netzpause kamen Pakete im Schub, und ein fehlendes galt nach vier weiteren sofort als verloren.], [Anzahl *und* 20 ms abwarten.], [behoben],
    [F4], [Das stumme Gerät von miniaudio liefert Callbacks in Schüben bis 50 ms. Damit ließ sich nichts messen.], [Eigene Attrappe `PretendDevice`.], [umgangen],
    [F5], [Unter Linux bekam ein Socket auch Pakete von Gruppen, denen nur andere Sockets beigetreten waren.], [`IP_MULTICAST_ALL = 0`.], [behoben],
    [F6], [Ein Rechner, der kurz stockte, verbog die Zeitfilter. Der Empfänger blieb danach lange stumm oder lag viele Sekunden daneben.], [Ausreißern nicht folgen, Rate begrenzen, echten Verlust erkennen.], [behoben],
    [F7], [Die erste Fassung dieser Erkennung zählte Callbacks. Ein Schluckauf sah damit aus wie ein Verlust.], [Vergangene Zeit messen. Ein eigener Test hat es gefunden.], [behoben],
    [F8], [`vergil-calibrate` hing am Ende: Ein Datagramm, das vor dem Schließen des Sockets kam, meldet sich ohne Fehler.], [Vor dem nächsten Lesen `is_open()` prüfen.], [behoben],
    [F9], [Ein falsch geschriebener Name in der Konfigurationsdatei wurde stillschweigend übergangen.], [Als Fehler behandeln (E16).], [behoben],
    [F10], [`ClockSync::state()` meldete nie, dass die Messungen ausbleiben.], [Zustand `Holdover` mit Dauer.], [behoben],
    [F11], [Auf einem stark belasteten Rechner scheitert der Smoke-Test.], [Ursache ist der Rechner; der Test warnt bei Last.], [dokumentiert],
    [F12], [Unter PulseAudio gingen beim Start Pakete verloren. Das virtuelle Ausgabegerät (`module-null-sink`) holt nach dem ersten Callback bis zu zwei Sekunden lang nichts ab.], [Eigenart des Geräts: Der Ring läuft über, danach setzt der Empfänger wieder ein. Zwei eigene Fehler kamen dabei ans Licht, F14 und F15.], [geklärt],
    [F13], [Unter Windows machte ein Makro aus `windows.h` ein `std::max` unbrauchbar, und das Projekt ließ sich nicht bauen.], [`NOMINMAX` für das ganze Projekt. Die CI hat es gefunden.], [behoben],
    [F14], [Startete der Sender neu oder lief der Ring über, spielte der Empfänger Reste des alten Stroms nach der neuen Zeitachse.], [Wegwerfen, was vor der neuen Zeitachse liegt.], [behoben],
    [F15], [Verlor die Soundkarte Ton, galt das 250 ms lang als Schluckauf. So lange spielte der Empfänger zur falschen Zeit.], [Auf den Abstand achten: Bleibt er 50 ms lang gleich, war es kein Schluckauf.], [behoben],
    [F16], [Ist der Rechner in den ersten Sekunden stark ausgelastet, kann ein Empfänger einige Sekunden lang 5 bis 30 ms danebenliegen.], [Noch keine. Uhrenservo und Zeitfilter regeln am Anfang schnell und folgen dabei auch verspäteten Ereignissen.], [offen],
  ),
  caption: [Funde während der Entwicklung.],
) <tab-funde>

== Was man daraus lernen kann

*Fehler verstecken sich in der Zeit.* F3 und F7 sind Varianten desselben Irrtums: Die Zahl der Ereignisse wurde für die vergangene Zeit gehalten. Auf einem ruhigen Rechner ist das dasselbe. Unter Last kommen zehn Ereignisse auf einmal, und nichts stimmt mehr. F6 ist verwandt: Dort galt ein verspäteter Callback als Zeichen für eine langsame Uhr.

#merke[Wer Ereignisse zählt und Zeit meint, hat einen Fehler, der sich nur unter Last zeigt.]

*Erst die Messung in Ordnung bringen.* Mit dem stummen Gerät von miniaudio (F4) schwankten die Ergebnisse stärker als jeder Effekt, der zu messen war. Erst die gleichmäßige Attrappe machte den Unterschied zwischen 50 µs und 3 ms sichtbar.

*Auch ein fremder Fehler lohnt die Suche.* F12 sah nach einer Eigenart von PulseAudio aus, und das ist es auch. Die Suche danach führte aber zu F14 und F15. Beide haben mit PulseAudio nichts zu tun: F14 zeigte sich auch bei einem Neustart des Senders mit großer Latenz, F15 bei jeder Lücke der Soundkarte.

*Einem fehlgeschlagenen Test nicht vorschnell eine Ursache geben.* Als der Smoke-Test scheiterte (F11), lag der Verdacht „Last“ nahe. Belegt war er erst, als alte und neue Fassung nebeneinander liefen und ein Messprogramm *ohne* Vergil auf demselben Rechner Verzögerungen bis 306 ms zeigte. Beide Fassungen scheiterten, und beide bestanden, sobald die Last weg war.

#fragen(
  [Was haben F3 und F7 gemeinsam?],
  [Warum stehen in der Liste auch Funde, die nicht behoben sind?],
  [Wie ließe sich entscheiden, ob ein fehlgeschlagener Smoke-Test am Rechner liegt oder am Programm?],
)
