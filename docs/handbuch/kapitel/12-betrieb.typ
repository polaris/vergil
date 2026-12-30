#import "../../vorlage.typ": *

= Betrieb und Konfiguration <kap-betrieb>

Dieses Kapitel führt vom Quelltext zur laufenden Anlage: bauen, installieren, einstellen, einmessen, überwachen und Fehler finden.

#vorsicht[Die Schritte wurden unter Linux auf derselben Prozessorarchitektur erprobt, die ein Raspberry Pi hat (`aarch64`), aber in Containern und ohne echte Soundkarte. Ein Durchlauf auf einem echten Raspberry Pi steht noch aus.]

== Bauen und installieren <kap-betrieb-installation>

Gebraucht werden ein C++20-Compiler, CMake ab 3.21, Python und Conan 2:

```console
$ sudo apt install git cmake g++ pipx
$ pipx install conan && conan profile detect
$ git clone https://github.com/polaris/vergil && cd vergil
$ conan install . --output-folder=build --build=missing \
        -s build_type=Release -s compiler.cppstd=20
$ cmake --preset conan-release
$ cmake --build --preset conan-release
$ ctest --preset conan-release
$ sudo cmake --install build/build/Release
```

Auf einem Pi mit wenig Speicher hilft `--parallel 1` beim Bauen. Wer mehrere gleiche Geräte hat, baut auf einem und kopiert die Programme; dann `VERGIL_NATIVE_ARCH` ausgeschaltet lassen.

#figure(
  table(
    columns: (auto, 1fr),
    table.header[Ziel][Inhalt],
    [`/usr/local/bin/`], [`vergil-sender`, `vergil-receiver`, `vergil-ctl`, `vergil-calibrate`],
    [`/etc/vergil/`], [`sender.toml`, `receiver.toml`; vorhandene Dateien bleiben unangetastet],
    [`/etc/systemd/system/`], [`vergil-sender.service`, `vergil-receiver.service`],
  ),
  caption: [Was die Installation unter Linux ablegt.],
)

== Die Konfigurationsdateien <kap-betrieb-konfiguration>

Jede lange Option der Kommandozeile ist auch eine Einstellung, ohne die beiden Striche davor. Die mitgelieferte Datei für Empfänger enthält alles, was man üblicherweise ändert:

#auszug("packaging/config/receiver.toml", "# How this receiver appears in vergil-ctl.", bis: "#networkInterface", sprache: "toml")

Für einen gewöhnlichen Raum genügen drei Zeilen: `name`, `outputDevice` und `outputLatency`. Beim Sender kommen Latenz und Fehlerkorrektur dazu:

#auszug("packaging/config/sender.toml", "# Milliseconds from capture to the speakers", bis: "fecStride", sprache: "toml")

Ein unbekannter Name ist ein *Fehler*, das Programm startet dann nicht. Das ist Absicht. Wer `outputlatency` statt `outputLatency` schreibt, soll es sofort erfahren und nicht erst, wenn ein Raum nachhallt. Optionen auf der Kommandozeile gehen der Datei vor.

=== Die wichtigsten Einstellungen

#figure(
  table(
    columns: (auto, auto, 1fr),
    table.header[Einstellung][Voreinstellung][Wann ändern?],
    [`name`], [Rechnername], [Immer sinnvoll: `kueche` sagt mehr als `raspberrypi`.],
    [`outputDevice`], [Standardgerät], [Wenn es mehrere Ausgänge gibt. Ein eindeutiger Teil des Namens genügt.],
    [`outputLatency`], [0], [Nach der Kalibrierung.],
    [`volume`], [100], [Lautstärke nach dem Start.],
    [`sender`], [der erste], [Bei mehreren Sendern.],
    [`latency` (Sender)], [100], [Höher bei Aussetzern im WLAN, niedriger bei Kabel.],
    [`fec`, `fecStride` (Sender)], [4, 2], [Siehe @kap-sender-fec. Bei reinem Kabelnetz `fec = 0`.],
    [`networkInterface`], [automatisch], [Der Sender braucht sie bei mehreren Netzen, der Empfänger fast nie.],
    [`kernelTimestamps`], [aus], [Nur auf allen Geräten zugleich.],
  ),
  caption: [Einstellungen, die im Alltag vorkommen. Alle weiteren zeigt `--help`.],
)

== Als Dienst <kap-betrieb-dienst>

```console
$ sudo nano /etc/vergil/receiver.toml
$ sudo systemctl daemon-reload
$ sudo systemctl enable --now vergil-receiver
$ journalctl -u vergil-receiver -f
```

#auszug("packaging/systemd/vergil-receiver.service.in", "[Service]", bis: "RestrictAddressFamilies", sprache: "ini", markiert: ("Restart=always", "DynamicUser=yes", "LimitRTPRIO=95"))

- *`Restart=always`.* Beim Hochfahren fehlt manchmal noch die USB-Soundkarte oder, beim Sender, das Netz. Das Programm endet dann mit einer klaren Meldung, und systemd versucht es nach drei Sekunden erneut. Eine eigene Warteschleife ist nicht nötig. Einem Empfänger genügt es, wenn das Netz später dazukommt: Er sucht weiter, bis er einen Sender hört.
- *`DynamicUser=yes`.* Der Dienst läuft unter einem Benutzer, den es nur währenddessen gibt. Zugriff auf die Soundkarte bekommt er über die Gruppe `audio`.
- *`LimitRTPRIO=95`.* Erlaubt Echtzeitpriorität ohne Root-Rechte.
- *Der letzte Block* nimmt dem Dienst alles, was er nicht braucht: Schreibzugriff, Heimverzeichnisse, Kernel-Einstellungen, andere Arten von Sockets.

#vorsicht[Die Dienste sprechen direkt mit ALSA. Auf einem System mit Desktop hält meist PipeWire oder PulseAudio die Soundkarte besetzt. Für einen Empfänger ist ein System ohne Desktop die beste Wahl.]

== Einen Raum einrichten

+ Pi, Soundkarte und Lautsprecher anschließen, möglichst per Kabel ans Netz.
+ Bauen oder Programme kopieren, `sudo cmake --install`.
+ `vergil-receiver --enumOutputDevices` zeigt die Namen der Ausgänge.
+ In `/etc/vergil/receiver.toml` `name` und `outputDevice` eintragen.
+ Dienst einschalten. `vergil-ctl list` muss den Raum mit `playing` zeigen.
+ Mit `vergil-calibrate -r NAME` messen, `outputLatency` eintragen, Dienst neu starten, noch einmal messen.

== Die Statuszeile lesen <kap-betrieb-status>

Der Empfänger schreibt jede Sekunde eine Zeile, auf dem Terminal immer an dieselbe Stelle, sonst untereinander. So könnte sie aussehen (hier umbrochen):

```
[42s]  drift +38.1 ppm  jitter 85/310 us  clock +5120.4 us
  loop +38.0 ppm err -3.4 us  lead 96.8-99.7 ms  headroom 4380  ring 4560-4810
  recovered 3  lost 0  drops 0  underruns 0  trimmed 512
  sender 48001.20 Hz (+25.0 ppm)  device 47999.37 Hz (-13.1 ppm)
```

#figure(
  table(
    columns: (auto, 1fr, 1fr),
    table.header[Feld][Bedeutung][gut ist],
    [`drift`], [Unterschied zwischen Sender- und eigener Soundkarte], [unter etwa 100 ppm],
    [`jitter`], [Streuung der Ankunftszeiten, Mittel und Maximum], [am Kabel unter 1 ms],
    [`clock`], [geschätzter Offset zur Masterzeit; dahinter der Zustand, falls nicht `Locked`], [kein Zusatz],
    [`loop`], [Korrektur des Resamplers], [ungefähr gleich `drift`],
    [`err`], [wie weit dieser Empfänger nach seiner Uhr daneben liegt], [unter etwa 100 µs],
    [`lead`], [wie lange vor ihrem Termin Pakete ankommen], [Minimum deutlich über 0],
    [`headroom`], [Reserve im Ring in Frames, schlechtester Moment], [deutlich über 0],
    [`recovered`, `lost`], [reparierte und endgültig verlorene Pakete], [`lost` steht still],
    [`drops`], [Pakete, für die im Ring kein Platz war, weil die Soundkarte zu lange keinen Ton abholte], [steht nach dem Start still],
    [`underruns`], [Frames, die als Stille ausgegeben wurden], [steht still],
  ),
  caption: [Die Statuszeile. Seltene Ereignisse wie `realigns` erscheinen erst, wenn sie einmal vorkamen.],
)

== Fehlersuche <kap-betrieb-fehler>

#figure(
  table(
    columns: (1fr, 1.1fr, 1.3fr),
    table.header[Beobachtung][Wahrscheinliche Ursache][Abhilfe],
    [`Looking for a sender`, sonst nichts], [Multicast kommt nicht durch, oft im WLAN oder zwischen zwei Netzen], [Beide Geräte per Kabel an denselben Switch. Am Zugangspunkt „Client-Isolation“ und Multicast-Filter prüfen.],
    [„announces a stream, but none of its packets arrive“], [Steuergruppe geht durch, Audiogruppe nicht], [Firewall für UDP 12345 und 12346 öffnen, IGMP-Snooping prüfen.],
    [„No network interface, or more than one“], [Sender in mehreren Netzen], [`networkInterface` setzen.],
    [„uses this group, but this receiver needs version“], [Verschiedene Programmversionen], [Überall denselben Stand installieren.],
    [`lost` wächst], [WLAN zu schlecht], [Kabel, sonst `fecStride` und `latency` erhöhen.],
    [`lead` geht gegen 0], [Latenz zu klein], [`latency` am Sender erhöhen.],
    [`realigns` wächst], [Rechner überlastet, Threads kommen zu spät], [Last senken, Echtzeitpriorität prüfen.],
    [„Could not give the receive thread real-time priority“], [fehlendes Recht], [Als Dienst starten oder `rtprio` in `limits.conf` erlauben.],
    [Ein Raum hallt nach], [`outputLatency` falsch], [@kap-kalibrierung],
    [„Failed to open the output device“], [Gerät belegt], [Desktop-Soundserver beenden.],
    [Dienst startet immer neu], [steht im Journal], [`journalctl -u vergil-receiver -n 50`],
  ),
  caption: [Häufige Probleme.],
) <tab-fehler>

== Rückgabewerte

#figure(
  table(
    columns: (auto, 1fr),
    table.header[Code][Bedeutung],
    [0], [Erfolg],
    [1], [Netz: keine brauchbare Schnittstelle, Socket oder Uhrenabgleich gescheitert],
    [2], [Audio: kein Gerät, oder es ließ sich nicht öffnen],
    [3], [Eine Datei ließ sich nicht schreiben],
    [4], [`vergil-ctl`, `vergil-calibrate`: ein Gerät antwortet nicht oder ist nicht brauchbar],
    [5], [`vergil-calibrate`: abgebrochen, bevor ein Ergebnis vorlag],
    [über 100], [Kommandozeile oder Konfigurationsdatei fehlerhaft],
  ),
  caption: [Rückgabewerte aller Programme.],
)

#fragen(
  [Warum wartet das Programm beim Start nicht selbst auf eine fehlende Soundkarte?],
  [Warum bricht es bei einer unbekannten Einstellung ab?],
  [`loop` zeigt +38 ppm und `drift` auch. Ist das gut oder schlecht?],
  [`lead` schwankt zwischen 2 und 99 ms. Was bedeutet das, und was hilft?],
  [Woher bekommt der Dienst das Recht auf Echtzeitpriorität?],
)
