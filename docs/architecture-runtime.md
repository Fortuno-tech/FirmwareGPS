# Architecture réellement exécutée

Ce document décrit le câblage exécuté par `setup()` et les tâches démarrées
dans `src/main.cpp`. Le document Word « 02 - Firmware Architecture
Specification » décrit une architecture cible plus large; ses composants
non câblés ci-dessous ne sont pas des fonctions firmware disponibles.

## Chemin de démarrage et contrôle local

1. `setup()` force le relais à l'état coupé avant le reste de l'initialisation.
   Le profil `production` exige ensuite Secure Boot et Flash Encryption actifs;
   le profil de développement n'exécute pas cette garde.
2. NVS et le propriétaire du modem sont initialisés. Un appareil non provisionné
   reste dans l'état HALT, relais coupé, jusqu'à un provisioning série valide.
3. `Application` démarre `SystemController`, qui initialise l'authentification,
   la télémétrie, les diagnostics, le relais, RFID, EventBus et connectivité.
4. `Scheduler` appelle le cycle `SystemController::update()` toutes les 100 ms
   sur le cœur applicatif. Il traite les événements/commandes relais, l'état
   RFID et la machine à états locale. Les appels réseau, l'enregistrement modem,
   la connexion MQTT et le polling GNSS sont effectués dans des tâches réseau
   séparées.

## Composants câblés

| Domaine | Implémentation exécutée |
|---|---|
| Relais | `RelayManager` et `RelayDriver`; le contrôleur soumet les actions et le gestionnaire applique la politique |
| RFID | `RfidDriver` PN532 via `I2cHal`, `RfidService`, `AuthenticationService` et `AuthenticationManager` |
| Modem/GNSS/RTC | `Sim7600Driver`, `Sim7600Service`, `Sim7600GnssDriver`, `GpsService`, `RtcDriver`; `ConnectivityTask` gère les opérations connectivité |
| MQTT | `CellularMqttClient`, `MqttPublishTask`, `MqttCommandHandler`, file de publication et sécurité de commande |
| Télémétrie/outbox | `TelemetryService`, `TelemetryManager`, `TelemetryOutbox` et `SdOutboxStorage`; le replay réseau est best-effort |
| Persistance/sécurité | `StorageService`, `SecurityService`, NVS et SD |
| Tâches transverses | `Scheduler`, `EventBus`, `Logger`, `Watchdog`, diagnostic et gestion d'alertes |

`ConnectivityTask` et `MqttPublishTask` s'exécutent sur le cœur réseau.
Le cycle de contrôle est lancé par `Scheduler` sur le cœur applicatif.
L'UART du SIM7600 et le bus I2C partagé sont protégés par mutex à attentes
bornées dans les chemins documentés dans
[connectivity-task-isolation.md](./connectivity-task-isolation.md).
Cette propriété logicielle ne constitue pas une validation HIL.

## Configuration consolidée

`include/config/pin_config.h` reste la source de vérité des broches et contient
également leur nom lisible pour les diagnostics. Les définitions MQTT de topics
(anciens gabarits et suffixes utilisés par le builder) sont regroupées dans
`src/services/mqtt/mqtt_topics.h`; les commandes AT et les niveaux QoS sont
regroupés dans `include/config/sim7600_mqtt_config.h`. Ces regroupements ne
changent pas le câblage runtime ni le format des topics publiés.

Les journaux texte du Logger sont persistés sur la SD sous `/fortico/` et
classés selon leur tag (`mqtt/`, `gps/`, `network/`, `rfid/`, `security/`,
`storage/`, `telemetry/`, `fuel/`, `battery/`, `button/`, `led/` ou `system/`).
Chaque sous-dossier texte est créé à la première ligne de son domaine.
Les instantanés fuel/batterie sont ajoutés à `telemetry/telemetry.log` lorsqu'un
état change ou après cinq minutes sans changement; la mesure continue d'être
coalescée pour limiter les écritures. Les changements de motif LED et les
pressions SOS ont leurs fichiers dédiés. Les lignes non reconnues vont dans
`system/`; les lignes mal formées vont dans `log/fortico.log`. Les
enregistrements JSONL structurés et audits restent dans `log/fortico.jsonl`.

## Surveillance de la batterie Li-Po 3S

La mesure INA219 lit uniquement la tension du bus (I2C `0x40`); le pourcentage
est une estimation grossière entre 10,5 V et 12,6 V. La surveillance est
désactivée par défaut avec `FEATURE_BATTERY_MONITORING_ENABLED`; sans capteur,
le firmware continue de démarrer et indique `available: false` avec tension
et pourcentage à `null` en JSON. Une fois activée, la mesure est échantillonnée
chaque seconde. Les états faible et critique utilisent des échantillons
confirmés et une hystérésis (11,4/11,7 V et 10,5/10,8 V); ils déclenchent des
événements d’alerte et de rétablissement. Les deux options
`FEATURE_BATTERY_MONITORING_ENABLED` et `FEATURE_POWER_MANAGER_ENABLED` restent
désactivées jusqu’au raccordement et à la validation du pack.

Lorsque les deux options sont explicitement activées et que l’état critique est
confirmé, le firmware tente d’envoyer un instantané batterie par MQTT, attend
jusqu’à ce que le worker MQTT confirme la publication au client, avec un délai
maximal de deux minutes. Si l’état du relais est `ENGAGED`, le DeepSleep est
différé pour ne pas couper le moteur. Dans les autres cas, les tâches MQTT et
connectivité, puis les drivers, sont arrêtés avant le DeepSleep matériel. Un
timer RTC réveille l’ESP32 après une heure; le firmware redémarre,
rééchantillonne la batterie et recommence le cycle si elle est toujours
critique. En restant éveillé avec la batterie critique, les mesures batterie
identiques sont coalescées à une publication par heure. Le scheduler FreeRTOS
ne s’exécute pas pendant le DeepSleep et ne peut donc pas continuer en
arrière-plan.

L’arrêt logiciel actuel du service SIM7600 ne garantit pas sa mise hors
tension; la consommation réelle en DeepSleep dépend aussi du comportement
matériel du modem et des autres périphériques alimentés. Valider le courant de
repos sur le montage final avant d’activer cette fonction. Le succès de la
publication correspond à l’acceptation par le client MQTT, pas à une
confirmation applicative du serveur.

## Modules prévus mais absents ou différés

- `gps_driver.*` était un stub vide remplacé par `Sim7600GnssDriver`; les deux
  fichiers ont été retirés.
- `mqtt_service.*` et `topic_router.*` étaient des stubs vides remplacés dans
  le chemin actif par `CellularMqttClient`, `MqttPublishTask` et
  `MqttCommandHandler`; les stubs ont été retirés.
- `network_service.*` était un stub vide remplacé par `ConnectivityTask` et
  `Sim7600Service`; les deux fichiers ont été retirés.
- `ota_service.*` était un stub vide et n'est pas implémenté. Le dépôt possède
  `OtaManager` et un vérificateur de signature partiels, mais aucun chemin de
  téléchargement/installation/rollback OTA de bout en bout; les stubs ont été
  retirés et l'OTA reste hors périmètre de release.
- `TrackingManager` n'est pas câblé au runtime. Ses deux fichiers vides sont
  conservés explicitement hors périmètre, car la spécification Word le cite
  encore. Les données GNSS actives passent par `GpsService` et le contrôleur.

Les autres définitions de `task_config.h` décrivent des valeurs de référence;
elles ne prouvent pas à elles seules la création d'une tâche. Pour la
validation matérielle, se reporter au [plan HIL](./hil-test-plan.md).
