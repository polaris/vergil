#import "../../vorlage.typ": *

= Build, Tests und Messungen <kap-werkzeuge>

Ein Programm, das *fast* synchron spielt, sieht auf den ersten Blick aus wie eines, das synchron spielt. Dieses Kapitel zeigt, womit sich der Unterschied feststellen lässt, und was die Messungen ergeben haben.

== Der Build <kap-werkzeuge-build>

*Conan* holt die vier Bibliotheken in festen Versionen und erzeugt daraus CMake-Presets. *CMake* baut je Verzeichnis eine Bibliothek oder ein Programm.

#auszug("conanfile.txt", "[requires]", bis: "cli11", sprache: "ini")

#figure(
  table(
    columns: (auto, auto, 1fr),
    table.header[Option][Voreinstellung][Wirkung],
    [`VERGIL_NATIVE_ARCH`], [aus], [Optimiert für den Prozessor des Baurechners. Die Programme laufen dann nur dort sicher.],
    [`VERGIL_WARNINGS_AS_ERRORS`], [aus], [Jede Warnung bricht den Build ab.],
    [`VERGIL_SANITIZE_THREAD`], [aus], [Baut mit ThreadSanitizer. Braucht ein eigenes Build-Verzeichnis.],
    [`VERGIL_CONFIG_DIR`, `VERGIL_SYSTEMD_DIR`], [`/etc/vergil`, `/etc/systemd/system`], [Ziele der Installation unter Linux.],
  ),
  caption: [Die Optionen des Builds.],
)

Ist nichts angegeben, entsteht ein Release-Build mit Link-Time-Optimierung. Das Ziel `clang-tidy` prüft alle Quellen und schreibt jede Meldung nur einmal in einen Bericht, auch wenn sie aus einem Header stammt, den zwanzig Dateien einbinden.

== Unit-Tests <kap-werkzeuge-tests>

182 Tests prüfen die Bausteine ohne Netz und ohne Soundkarte. Möglich ist das, weil diese Klassen Zeit und Daten als Argumente bekommen. Ein vertauschtes Paket nachzustellen kostet zwei Zeilen, der Rest prüft das Ergebnis:

#auszug("tests/test_stream_assembler.cpp", "TEST_CASE(\"swapped packets are put back in order\"", davor: 1)

`Rig` baut Pakete, deren Abtastwerte ihre Nummer verraten, und stellt eine künstliche Uhr. `played()` liest den Ring und prüft, was darin steht.

Vier Tests lohnen einen eigenen Blick:

- *Die ganze Kette im Kleinen* (`test_rate_loop.cpp`): ein simulierter Sender mit falsch gehendem Quarz, ein Netz mit Zittern, ein Empfänger mit eigener Uhr. Der Test glaubt dem Regelkreis nicht, was er über sich sagt, sondern vergleicht den gehörten mit dem gemeinten Frame.
- *Zufällige Verluste* (`test_fec.cpp`): Pakete gehen zufällig verloren. Danach muss jedes entweder richtig oder als Stille gespielt sein, und zwar *an seiner Stelle*.
- *Vom Paket bis zum Lautsprecher* (`test_playback.cpp`): Empfangsweg und Audiothread sind echt, nur die Soundkarte ist simuliert, und sie holt auch einmal eine Sekunde lang nichts ab. Jeder Abtastwert trägt den Zeitpunkt seiner Aufnahme. So sieht man am Ausgang, was wann zu hören ist.
- *Der ausgelastete Rechner* (`test_time_filter.cpp`): Callbacks bleiben 300 ms liegen und kommen dann alle auf einmal, oder der Rechner ist so beschäftigt, dass die meisten zu spät kommen, auch der allererste. Die Zeitachse darf sich nicht verbiegen.

== Der Smoke-Test <kap-werkzeuge-smoke>

`tools/smoke_test.py` startet einen echten Sender und zwei echte Empfänger, dazu `vergil-ctl`. Nur die Soundkarten sind Attrappen:

```console
$ python3 tools/smoke_test.py --bin-dir build/build/Release -n en0
```

Die Attrappe `PretendDevice` ruft den Callback in einem gleichmäßigen Takt auf, und dieser Takt geht mit Absicht falsch: beim ersten Empfänger um +60 ppm, beim zweiten um −80. Der Regelkreis muss das ausgleichen.

Gemessen wird mit einem Kniff. Laufen alle auf *einem* Rechner, ist die lokale Zeit zugleich die Masterzeit. Der Empfänger weiß das nicht und schätzt trotzdem. Das Protokoll (`--log`) enthält beide Zeiten, also lässt sich der Fehler seiner Schätzung ausrechnen:

#auszug("include/playout_log.h", "// The frame heard has presentation time", bis: "// output latencies.")

Der Test schlägt fehl, wenn Pakete fehlen, ein Ring leerläuft, sich ein Empfänger neu ausrichten muss oder beide im Mittel mehr als 500 µs auseinanderliegen. `tools/compare_playout.py` wertet dieselben Protokolle ausführlicher aus.

#vorsicht[Der Smoke-Test braucht einen Rechner, der wenig zu tun hat. Hält ein anderes Programm die Threads um Dutzende Millisekunden auf, schlägt er fehl, ohne dass an Vergil etwas falsch wäre. Er warnt bei hoher Last. Aus demselben Grund läuft er nicht in der CI.]

== Messwerte <kap-werkzeuge-messungen>

#figure(
  table(
    columns: (1.1fr, 1fr, 1.2fr),
    table.header[Versuch][ohne die Maßnahme][Ergebnis],
    [Zwei Empfänger, ruhiger Rechner], [], [mittlerer Abstand 89 µs; in späteren Läufen 47, 50 und einmal 447 µs],
    [mit Netzzittern], [], [28 µs],
    [mit 2 % Verlust], [], [11 µs],
    [mit vertauschten Paketen], [], [46 µs],
    [Zwölf Läufe mit je vier Empfängern, ruhiger Rechner], [], [zwei Empfänger eines Laufs im Median 40 µs auseinander, höchstens 280 µs],
    [2 % zufällige Verluste, 25 s], [103 Pakete verloren], [3 verloren, 97 repariert],
    [Verluste in Bündeln, 25 s], [109 Pakete verloren], [29 verloren, 79 repariert],
    [Empfänger 300 ms angehalten], [3 Neuausrichtungen, über 10 s bis zu 2,7 ms daneben], [keine Neuausrichtung, höchstens 0,35 ms],
    [Sender 300 ms angehalten], [bis zu 3,3 ms daneben], [höchstens 0,21 ms],
    [Soundkarte setzt 300 ms aus], [250 ms lang Ton zur falschen Zeit], [50 ms lang],
    [Sender neu gestartet, 550 ms Latenz], [350 ms lang Ton zur falschen Zeit], [kein falscher Ton],
    [Alle Programme beim Start immer wieder für 2–40 ms angehalten], [bis zu 5,4 ms daneben], [höchstens 0,9 ms],
    [ebenso, für bis zu 100 ms], [bis zu 35 ms daneben, 3,9 s lang über 5 ms], [höchstens 1,2 ms],
    [Empfänger 30 s lang immer wieder 20–100 ms ohne Prozessor, 24 Versuche], [größter Fehler im Median 32 ms, höchstens 94 ms], [im Median 3,5 ms, höchstens 12,8 ms (F20 in @tab-funde)],
    [Die Uhr eines Empfängers geht plötzlich 400 ppm langsamer, 14 Versuche], [bis zu 3,4 ms daneben], [höchstens 0,21 ms],
    [Sie wird um 5 ms nachgestellt, wie von NTP (Zeitkonstante 8 s), 14 Versuche], [bis zu 2,5 ms daneben], [höchstens 0,20 ms],
    [Ein anderer Sender übernimmt, 18 Versuche], [5 bis 11 s kein Ton], [1,5 bis 2 s kein Ton],
    [Kalibrierung, zwei virtuelle Räume mit 30 ms Unterschied], [], [30,16 ms gemessen, Streuung 0,05–0,06 ms],
    [ThreadSanitizer: alle Tests und Smoke-Test], [], [kein Bericht],
  ),
  caption: [Messungen vom Dezember 2026. Alle liefen auf einem einzigen Rechner in Linux-Containern mit künstlichen Netzstörungen und ohne echte Soundkarten.],
) <tab-messwerte>

Vier Dinge sind beim Lesen wichtig:

- *Die Mikrosekunden gelten für diesen Aufbau.* Zwischen zwei echten Rechnern kommt der Fehler durch ungleiche Laufzeiten hinzu, und zwischen echten Soundkarten die Unsicherheit der Kalibrierung. Realistisch sind dort eher Zehntel Millisekunden.
- *Die Werte streuen von Lauf zu Lauf.* Dass der Versuch mit Verlusten besser abschneidet als der ohne, ist Zufall und keine Eigenschaft der Fehlerkorrektur. Auch der Lauf mit 447 µs gehört dazu: Er blieb knapp unter der Grenze von 500 µs, und seine Ursache ist nicht untersucht.
- *Die verstellten Uhren sind künstlich.* Eine vorgeladene Bibliothek ändert die Uhr eines einzelnen Empfängers oder des zweiten Senders. Ein echter NTP-Dienst war nicht beteiligt.
- *Rund 0,8 ms gehören dem Aufbau.* So viel zu spät wacht die Attrappe der Soundkarte im Container immer auf. In den drei Zeilen mit immer wieder aufgehaltenen Programmen steckt das mit drin, bei den verstellten Uhren ist es abgezogen.

Der Rechenaufwand war gering. Im Container brauchte der Sender etwa 4 % und ein Empfänger etwa 2,4 % eines Prozessorkerns.

== CI <kap-werkzeuge-ci>

#auszug(".github/workflows/ci.yml", "        include:", bis: "conan-default", sprache: "yaml")

Bei jedem Push auf `main` und jedem Pull Request baut GitHub Actions auf Linux, macOS und Windows und lässt die Unit-Tests laufen. Unter Linux kommt eine Prüfung der installierten systemd-Units mit `systemd-analyze verify` dazu. Ein zweiter Auftrag wiederholt die Tests mit ThreadSanitizer: Die Zeiten eines geteilten Rechners sind für den Smoke-Test zu ungenau, aber Datenrennen zeigen sich trotzdem.

Schon der erste Lauf fand einen Fehler, der sich nur unter Windows zeigte (F13 in @tab-funde).

#vorsicht[Die CI spielt keinen Ton. Unter Windows sind damit Build und Unit-Tests belegt, aber nicht, dass Sender und Empfänger dort zusammenspielen.]

#fragen(
  [Warum laufen im Smoke-Test alle Programme auf demselben Rechner?],
  [Warum gehen die Attrappen der Soundkarten mit Absicht falsch?],
  [Der Smoke-Test schlägt fehl. Was prüft man als Erstes?],
  [Warum reichen die gemessenen 50 µs nicht als Aussage über zwei Räume?],
)
