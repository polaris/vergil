#import "../../vorlage.typ": *

// The two long tables may continue on the next page, but not in the middle of a row.
#show figure.where(kind: table): set block(breakable: true)
#set table.cell(breakable: false)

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
    [F16], [War der Rechner beim Start stark ausgelastet, lag ein Empfänger sekundenlang 5 bis 90 ms daneben: Uhrenservo und Zeitfilter folgten auch verspäteten Ereignissen.], [Von einem Fehler zählt nur, was keine Verspätung erklärt (@kap-uhren-zweifel, @kap-sender-verspaetung).], [behoben],
    [F17], [Die angezeigte Laufzeit war falsch, sobald die Uhren verschieden schnell gingen: bei 100 ppm Unterschied −294 statt 100 µs.], [Hin- und Rückweg *derselben* Messung nehmen, nicht die schnellsten zweier verschiedener.], [behoben],
    [F18], [Stellte NTP die Geschwindigkeit einer Uhr nach, hielt der Servo das für eine längere Laufzeit und verwarf gute Messungen. Der Ton lag Millisekunden daneben. Übernahm ein anderer Sender, blieb er 5 bis 11 s weg.], [Nichts mehr verwerfen. Seit F16 berücksichtigt der Servo die Laufzeit selbst (@kap-uhren-zweifel).], [behoben],
    [F19], [Verlangt ein Gerät 4096 Frames auf einmal, kam die Linie des Zeitfilters nicht zur Ruhe. Simuliert: bis zu 80 ms daneben.], [Callbacks desselben Augenblicks als einen zählen.], [behoben],
    [F20], [Bekommt ein Empfänger auf Dauer kaum Prozessorzeit, kommen nur 15 % der Callbacks pünktlich. Die Linie des Zeitfilters schwingt dann nach dem Start langsam aus. Sechs von 24 Empfängern lagen so über 5 ms daneben, höchstens 12,8 ms und bis zu 23 s lang.], [Noch keine. Pünktlichen Callbacks mehr Gewicht zu geben machte es in der Simulation schlimmer.], [offen],
  ),
  caption: [Funde während der Entwicklung.],
) <tab-funde>

== Was man daraus lernen kann

*Fehler verstecken sich in der Zeit.* F3 und F7 sind Varianten desselben Irrtums: Die Zahl der Ereignisse wurde für die vergangene Zeit gehalten. Auf einem ruhigen Rechner ist das dasselbe. Unter Last kommen zehn Ereignisse auf einmal, und nichts stimmt mehr. F6 ist verwandt: Dort galt ein verspäteter Callback als Zeichen für eine langsame Uhr.

#merke[Wer Ereignisse zählt und Zeit meint, hat einen Fehler, der sich nur unter Last zeigt.]

*Erst die Messung in Ordnung bringen.* Mit dem stummen Gerät von miniaudio (F4) schwankten die Ergebnisse stärker als jeder Effekt, der zu messen war. Erst die gleichmäßige Attrappe machte den Unterschied zwischen 50 µs und 3 ms sichtbar.

*Auch ein fremder Fehler lohnt die Suche.* F12 sah nach einer Eigenart von PulseAudio aus, und das ist es auch. Die Suche danach führte aber zu F14 und F15. Beide haben mit PulseAudio nichts zu tun: F14 zeigte sich auch bei einem Neustart des Senders mit großer Latenz, F15 bei jeder Lücke der Soundkarte.

*Störungen haben eine Richtung.* Ein beschäftigter Rechner macht Pakete und Callbacks später, nie früher. Wer mittelt, als läge die Wahrheit in der Mitte, liegt deshalb daneben. F16 ließ sich erst beheben, als Servo und Zeitfilter „zu spät“ und „zu früh“ verschieden behandelten.

*Eine Regel gegen Störungen auch ohne Störung prüfen.* Die erste Fassung der neuen Regel für das Zeitfilter bewährte sich auf dem ausgelasteten Rechner. Übersprang die Karte aber einmal 10 ms, lief die Linie davon und lag eine halbe Minute später 15 ms daneben. Eine andere Fassung hätte bei 4096 Frames je Abruf rund 700-mal in der Minute neu begonnen. Beides zeigten erst Simulationen mit ungestörten, aber ungewöhnlichen Geräten.

*Alte Schutzregeln prüfen, wenn eine bessere dazukommt.* Das Sieb des Servos war begründet und hatte eigene Tests. Nach der Lösung für F16 schützte es vor nichts mehr: Von 16 203 aufgezeichneten Messungen lag keine um mehr als 0,5 ms weiter daneben, als ihre Laufzeit erklärt. Geschadet hat es weiterhin (F18).

*Ein Höchstwert aus zwei Versuchen ist keiner.* Für F16 stand in diesem Handbuch zuerst „höchstens 3,8 ms“, gemessen an zwei Empfängern über 13 Sekunden. Mit 24 Empfängern über 30 Sekunden waren es 12,8 ms, und F20 kam ans Licht. Der Median lag dagegen fast genau dort, wo der angebliche Höchstwert gestanden hatte.

*Einem fehlgeschlagenen Test nicht vorschnell eine Ursache geben.* Als der Smoke-Test scheiterte (F11), lag der Verdacht „Last“ nahe. Belegt war er erst, als alte und neue Fassung nebeneinander liefen und ein Messprogramm *ohne* Vergil auf demselben Rechner Verzögerungen bis 306 ms zeigte. Beide Fassungen scheiterten, und beide bestanden, sobald die Last weg war.

#fragen(
  [Was haben F3 und F7 gemeinsam?],
  [Warum stehen in der Liste auch Funde, die nicht behoben sind?],
  [Wie ließe sich entscheiden, ob ein fehlgeschlagener Smoke-Test am Rechner liegt oder am Programm?],
)
