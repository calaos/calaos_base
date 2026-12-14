# Events & Notifications — EventManager, Push, E-mail

## Vue d'ensemble

Deux mécanismes de communication sortante, sans rapport l'un avec l'autre :

1. **EventManager** — diffusion interne des changements d'état vers les clients
   connectés (WebSocket, et HTTP via `poll_listen`).
2. **NotifManager** — notifications externes vers l'utilisateur (push mobile,
   e-mail).

Le premier est un protocole ; il est décrit ici jusqu'à la forme exacte des
octets. Pour le reste de l'API JSON (requêtes/réponses), voir
[08_http_api.md](08_http_api.md).

---

## L'enveloppe WebSocket réelle

**Fichiers :** [JsonApiHandlerWS.cpp:61-81](../src/bin/calaos_server/JsonApiHandlerWS.cpp),
[EventManager.cpp:198-209](../src/bin/calaos_server/EventManager.cpp)

Un événement poussé est un message **non sollicité** : il n'a **pas** de
`msg_id`, puisqu'il ne répond à aucune requête (`sendJson()` n'ajoute `msg_id`
que si un `client_id` non vide lui est passé, et `handleEvents()` n'en passe
aucun).

```json
{
  "msg": "event",
  "data": {
    "event_raw": "io_changed id:io_0 state:true",
    "type": "3",
    "type_str": "io_changed",
    "data": {"id": "io_0", "state": "true"}
  }
}
```
*(dérivé de [JsonApiHandlerWS.cpp:61-81](../src/bin/calaos_server/JsonApiHandlerWS.cpp)
et [EventManager.cpp:198-209](../src/bin/calaos_server/EventManager.cpp) —
aucun golden ne capture d'événement.)*

Forme, champ par champ :

| Champ | Type sur le fil | Contenu |
|---|---|---|
| `msg` | chaîne | toujours `"event"` |
| `msg_id` | — | **jamais présent** |
| `data.event_raw` | chaîne | représentation **plate url-encodée**, voir plus bas — ce n'est **pas** du JSON |
| `data.type` | **chaîne** | l'entier de l'énumération, stringifié (`Utils::to_string(getType())`) |
| `data.type_str` | chaîne | le nom court, voir la table des types |
| `data.data` | objet | les paramètres de l'événement, **toutes valeurs chaînes** (`Params::toJson()`) |

Le double niveau de `data` n'est pas une erreur de lecture : `data` (enveloppe
WS) contient un objet qui contient lui-même un `data` (les paramètres de
l'événement).

### Le format `event_raw`

`CalaosEvent::toString()`
([EventManager.cpp:211-227](../src/bin/calaos_server/EventManager.cpp))
concatène le `type_str` puis, pour chaque paramètre, `" " + url_encode(clé) +
":" + url_encode(valeur)`. C'est un format **plat**, hérité, à parser
soi-même ; il porte exactement la même information que `data.data`, mais
url-encodée et sans structure. Les paramètres suivent l'ordre alphabétique des
clés (`Params` est une `map`).

```
io_changed id:io_0 state:true
audio_volume_changed player_id:e40_player volume:42
room_changed new_room_name:Salon%20Sud old_room_name:Salon room_type:salon
```

Un client moderne doit lire `data.data` et ignorer `event_raw`.

### Filtrage : rien n'est envoyé avant le login

```cpp
void JsonApiHandlerWS::handleEvents(const CalaosEvent &event)
{
    if (!loggedin)
        return;
    ...
}
```
([JsonApiHandlerWS.cpp:61-69](../src/bin/calaos_server/JsonApiHandlerWS.cpp))

Tant que la session n'est pas authentifiée (`login` ou `login_service`), **aucun
événement n'est poussé** et rien n'est mis en attente : les événements survenus
avant le login sont perdus pour ce client. Il n'y a **pas** d'abonnement à
souscrire ni de filtre par type : dès que la session est authentifiée, elle
reçoit **tous** les événements. Une session `serviceScope` (sidecar MCP) les
reçoit aussi — le filtrage `scopeDenied` ne porte que sur les requêtes
entrantes.

---

## L'équivalent HTTP : `poll_listen`

**Fichiers :** [PollListenner.cpp](../src/bin/calaos_server/PollListenner.cpp),
[JsonApiHandlerHttp.cpp:536-645](../src/bin/calaos_server/JsonApiHandlerHttp.cpp)

Un client HTTP ne peut rien recevoir spontanément. Il ouvre donc une file
d'événements côté serveur, et vient la vider périodiquement. Trois sous-actions
(`action: "poll_listen"`, clé `type`) :

```json
// 1. Enregistrement
{"action": "poll_listen", "type": "register", "cn_user": "…", "cn_pass": "…"}
// → {"uuid":"<uuid v4>"}

// 2. Récupération (à répéter)
{"action": "poll_listen", "type": "get", "uuid": "<uuid>", "cn_user": "…", "cn_pass": "…"}

// 3. Libération
{"action": "poll_listen", "type": "unregister", "uuid": "<uuid>", "cn_user": "…", "cn_pass": "…"}
// → {"success":"true"} ou {"success":"false"} si l'uuid est inconnu
```
*(dérivé de [JsonApiHandlerHttp.cpp:536-645](../src/bin/calaos_server/JsonApiHandlerHttp.cpp).)*

La réponse à `get` est **plate** : ni `msg`, ni enveloppe `data`, juste un
tableau des objets événements accumulés depuis le dernier appel.

```json
{
  "success": "true",
  "events": [
    {"event_raw": "io_changed id:io_0 state:true",
     "type": "3", "type_str": "io_changed",
     "data": {"id": "io_0", "state": "true"}},
    {"event_raw": "audio_volume_changed player_id:e40_player volume:42",
     "type": "20", "type_str": "audio_volume_changed",
     "data": {"player_id": "e40_player", "volume": "42"}}
  ]
}
```
*(dérivé de [JsonApiHandlerHttp.cpp:620-641](../src/bin/calaos_server/JsonApiHandlerHttp.cpp) ;
les éléments du tableau sont produits par le même `CalaosEvent::toJson()` que la
voie WebSocket, donc identiques champ pour champ.)*

Points de comportement, tous vérifiés dans `PollListenner.cpp` :

- Un `uuid` inconnu (ou expiré) donne `{"success":"false"}` **sans** clé
  `events` ([PollListenner.cpp:108-114](../src/bin/calaos_server/PollListenner.cpp)).
- Chaque `get` **vide** la file et **réarme** le minuteur
  ([PollListenner.cpp:116-122](../src/bin/calaos_server/PollListenner.cpp)).
- Sans `get` pendant `TIMEOUT_POLLLISTENNER` = **300 s**, l'enregistrement est
  détruit ([PollListenner.h:28](../src/bin/calaos_server/PollListenner.h),
  [PollListenner.cpp:53-64](../src/bin/calaos_server/PollListenner.cpp)). Le
  `uuid` devient alors invalide et il faut se réenregistrer.
- La file n'est **pas bornée** : un client qui s'enregistre puis ne consomme pas
  fait croître la liste jusqu'au timeout.
- Un `type` absent ou inconnu renvoie `{}`.
- Ce n'est **pas** du long polling : `get` répond immédiatement, avec un tableau
  éventuellement vide.

---

## Table complète des types d'événements

Dérivée de l'énumération
([EventManager.h:37-71](../src/bin/calaos_server/EventManager.h)), de
`typeToString()`
([EventManager.cpp:141-196](../src/bin/calaos_server/EventManager.cpp)) et de
**tous** les appels à `EventManager::create()` du dépôt.

`type` sur le fil est la valeur entière de la colonne « n° », sous forme de
chaîne. `EventUnkown` (0) n'est jamais diffusé : `appendEvent()` le jette avec
un avertissement ([EventManager.cpp:38-42](../src/bin/calaos_server/EventManager.cpp)).

| n° | Constante | `type_str` | Clés de `data` | État |
|---:|---|---|---|---|
| 1 | `EventIOAdded` | `io_added` | `id`, `room_name`, `room_type` | ✅ [ListeRoom.cpp:839](../src/bin/calaos_server/ListeRoom.cpp) |
| 2 | `EventIODeleted` | `io_deleted` | `id`, `room_name`, `room_type` | ✅ [Room.cpp:88](../src/bin/calaos_server/Room.cpp) |
| 3 | `EventIOChanged` | `io_changed` | `id` + `state`, ou `id` + la propriété modifiée | ✅ ~40 sites (tous les IO, `set_param`) |
| 4 | `EventIOPropertyDelete` | `io_prop_deleted` | `id`, `param` | ✅ [JsonApi.cpp:731](../src/bin/calaos_server/JsonApi.cpp) |
| 5 | `EventRoomAdded` | `room_added` | — | ❌ **MORT** |
| 6 | `EventRoomDeleted` | `room_deleted` | — | ❌ **MORT** |
| 7 | `EventRoomChanged` | `room_changed` | variable, voir ci-dessous | ✅ [Room.cpp:125,130,140,150](../src/bin/calaos_server/Room.cpp), [JsonApi.cpp:2286](../src/bin/calaos_server/JsonApi.cpp) |
| 8 | `EventRoomPropertyDelete` | `room_prop_deleted` | — | ❌ **MORT** |
| 9 | `EventTimeRangeChanged` | `timerange_changed` | `id` | ✅ [JsonApi.cpp:2038](../src/bin/calaos_server/JsonApi.cpp) |
| 10 | `EventScenarioAdded` | `scenario_added` | `id` | ✅ [JsonApi.cpp:2093](../src/bin/calaos_server/JsonApi.cpp) |
| 11 | `EventScenarioDeleted` | `scenario_deleted` | `id` | ✅ [JsonApi.cpp:2082](../src/bin/calaos_server/JsonApi.cpp) |
| 12 | `EventScenarioChanged` | `scenario_changed` | `id` (dont, depuis T3.18, la réactivation manuelle `autoscenario reenable`) | ✅ [JsonApi.cpp:1885,2140,2163,2186](../src/bin/calaos_server/JsonApi.cpp), [Scenario/AutoScenario.cpp:302](../src/bin/calaos_server/Scenario/AutoScenario.cpp) |
| 13 | `EventAudioSongChanged` | `audio_song_changed` | `player_id` | ✅ [Squeezebox.cpp:267](../src/bin/calaos_server/Audio/Squeezebox.cpp), [RoonPlayer.cpp:276](../src/bin/calaos_server/Audio/RoonPlayer.cpp) |
| 14 | `EventAudioPlaylistAdd` | `playlist_tracks_added` | `player_id` | ✅ [Squeezebox.cpp:302](../src/bin/calaos_server/Audio/Squeezebox.cpp) |
| 15 | `EventAudioPlaylistDelete` | `playlist_tracks_deleted` | `player_id`, `position` | ✅ [Squeezebox.cpp:285](../src/bin/calaos_server/Audio/Squeezebox.cpp) |
| 16 | `EventAudioPlaylistMove` | `playlist_tracks_moved` | `player_id`, `from`, `to` | ✅ [Squeezebox.cpp:275](../src/bin/calaos_server/Audio/Squeezebox.cpp) |
| 17 | `EventAudioPlaylistReload` | `playlist_reload` | `player_id` | ✅ [Squeezebox.cpp:294](../src/bin/calaos_server/Audio/Squeezebox.cpp) |
| 18 | `EventAudioPlaylistCleared` | `playlist_cleared` | `player_id` | ❌ **INATTEIGNABLE**, voir ci-dessous |
| 19 | `EventAudioStatusChanged` | `audio_status_changed` | `player_id`, `state` (`play`/`pause`/`stop`) | ✅ [Squeezebox.cpp:327,337](../src/bin/calaos_server/Audio/Squeezebox.cpp), [RoonPlayer.cpp:300](../src/bin/calaos_server/Audio/RoonPlayer.cpp) |
| 20 | `EventAudioVolumeChanged` | `audio_volume_changed` | `player_id`, `volume` | ✅ [Squeezebox.cpp:348](../src/bin/calaos_server/Audio/Squeezebox.cpp), [RoonPlayer.cpp:310](../src/bin/calaos_server/Audio/RoonPlayer.cpp) |
| 21 | `EventTouchScreenCamera` | `touchscreen_camera_request` | `id` (la caméra) | ✅ [ActionTouchscreen.cpp:49](../src/bin/calaos_server/Rules/ActionTouchscreen.cpp) |
| 22 | `EventPushNotification` | `push_notif` | — | ❌ **MORT** comme événement (mais utilisé en base, voir ci-dessous) |
| 23 | `EventIOStatusChanged` | `io_status_changed` | `id` + les champs de `getStatusInfo()` | ✅ [MqttCtrl.cpp:877…793](../src/bin/calaos_server/IO/Mqtt/MqttCtrl.cpp) (10 sites) |

**23 types déclarés, 18 réellement émis, 5 inatteignables.**

Un `type_str` inconnu ne peut pas apparaître sur le fil : `typeToString()`
renvoie `"unkown"` en dernier recours, mais seul `EventUnkown` y mènerait, et
celui-là est jeté avant diffusion.

### Les 4 types morts

`EventRoomAdded` (5), `EventRoomDeleted` (6), `EventRoomPropertyDelete` (8) et
`EventPushNotification` (22) sont déclarés dans l'énumération et traduits par
`typeToString()`, mais **aucun `EventManager::create()` du dépôt ne les
utilise**. Aucun client ne les recevra jamais. En particulier : créer ou
supprimer une pièce ne notifie personne ; seules les modifications de pièce
existante (`room_changed`) le font.

Nuance importante pour `EventPushNotification` : il est mort **comme événement
diffusé**, mais sa valeur `22` est écrite comme `event_type` dans le journal
d'historique par `ActionPush::sendNotif()`
([ActionPush.cpp:103-119](../src/bin/calaos_server/Rules/ActionPush.cpp)). Un
client qui lit `eventlog` verra donc des lignes `event_type: "22"` — dont le
`event_raw` a une forme **différente** de celle des événements IO :
`{"message": "…", "pic_uid": "…"}`.

### Le 5ᵉ : `playlist_cleared`, masqué par une branche antérieure

`EventAudioPlaylistCleared` (18) **a** un site d'émission
([Squeezebox.cpp:305-312](../src/bin/calaos_server/Audio/Squeezebox.cpp)), mais
il est inatteignable. Le mécanisme exact :

```cpp
else if (p["2"] == "loadtracks" || p["2"] == "clear" ||
         p["2"] == "play" || p["2"] == "load")           // ligne 290
{
    ...
    EventManager::create(CalaosEvent::EventAudioPlaylistReload, ...);
}
else if (p["2"] == "addtracks" || p["2"] == "add")       // ligne 298
{ ... }
else if (p["2"] == "clear")                              // ligne 306 — jamais atteinte
{
    ...
    EventManager::create(CalaosEvent::EventAudioPlaylistCleared, ...);
}
```

La notification `playlist clear` du serveur Squeezebox correspond au test
`p["2"] == "clear"` de la **ligne 290**, qui fait partie d'une chaîne `else if`
antérieure : elle est consommée là, et émet `playlist_reload` (17). Le
`else if (p["2"] == "clear")` de la ligne 306 ne peut donc jamais s'exécuter.
**Un vidage de playlist arrive au client sous le type `playlist_reload`, jamais
sous `playlist_cleared`.** Un client ne doit pas attendre le type 18.

### `room_changed` : des clés différentes selon la cause

Contrairement aux autres, `room_changed` ne porte pas un jeu de clés stable —
chaque site d'émission a le sien :

| Cause | Clés de `data` |
|---|---|
| IO retiré d'une pièce ([Room.cpp:125](../src/bin/calaos_server/Room.cpp)) | `input_id_deleted`, `room_name`, `room_type` |
| Renommage ([Room.cpp:134](../src/bin/calaos_server/Room.cpp)) | `old_room_name`, `new_room_name`, `room_type` |
| Changement de type ([Room.cpp:144](../src/bin/calaos_server/Room.cpp)) | `old_room_type`, `new_room_type`, `room_name` |
| Changement de `hits` ([Room.cpp:154](../src/bin/calaos_server/Room.cpp)) | `old_room_hits`, `new_room_hits`, `room_name`, `room_type` |
| IO déplacé vers une pièce ([JsonApi.cpp:2286](../src/bin/calaos_server/JsonApi.cpp)) | `io_id_added`, `room_name`, `room_type` |

Noter l'asymétrie de nommage entre `input_id_deleted` et `io_id_added` : ce sont
bien deux clés distinctes, pas une faute de frappe de ce document.

### `io_status_changed` : les clés dépendent de ce que l'IO sait

Les paramètres sont ceux de `IOBase::getStatusInfo()`
([IOBase.cpp:363-377](../src/bin/calaos_server/IOBase.cpp)), qui n'ajoute une
clé que si l'information est disponible : `battery_level`, `connected`
(`"true"`/`"false"`), `wireless_signal`, `uptime`, `ip_address`, `wifi_ssid` —
plus `id`, ajouté par la surcharge à trois arguments de
`EventManager::create()`
([EventManager.cpp:124-135](../src/bin/calaos_server/EventManager.cpp)). Le même
jeu de clés se retrouve dans l'objet `status_info` de `get_io` / `get_home`.

---

## EventManager

**Fichier :** [src/bin/calaos_server/EventManager.h](../src/bin/calaos_server/EventManager.h)

Singleton. Point central de dispatch de tous les événements Calaos vers les
clients connectés.

### Création d'un événement

```cpp
// Événement sans paramètre
EventManager::create(CalaosEvent::EventIOChanged);

// Avec paramètres
EventManager::create(CalaosEvent::EventIOChanged, { {"id", ioId},
                                                    {"state", "true"} });

// Avec un id d'IO ajouté d'office sous la clé "id"
EventManager::create(CalaosEvent::EventIOStatusChanged, ioId, io->getStatusInfo());

// Sans log dans l'historique (4e/3e argument logHistory)
EventManager::create(CalaosEvent::EventIOChanged, p, false);
```

La diffusion n'est **pas** synchrone : `appendEvent()` empile l'événement et
arme un `Idler` qui vide la file au tour de boucle suivant
([EventManager.cpp:36-59](../src/bin/calaos_server/EventManager.cpp)). L'ordre
des événements est préservé, mais un client ne peut pas supposer qu'un événement
est arrivé avant la réponse à la requête qui l'a provoqué.

### Réception

```cpp
EventManager::Instance().newEvent.connect(
    [](const CalaosEvent &ev) { /* … */ }
);
```

Deux abonnés dans le serveur : `JsonApiHandlerWS` (un par connexion WebSocket,
[JsonApiHandlerWS.cpp:45](../src/bin/calaos_server/JsonApiHandlerWS.cpp)) et
`PollObject` (un par enregistrement `poll_listen`,
[PollListenner.cpp:32](../src/bin/calaos_server/PollListenner.cpp)).

### CalaosEvent

```cpp
class CalaosEvent {
    int evType;         // valeur de l'énumération
    Params evParams;    // paramètres, toujours chaîne → chaîne
    Json evObjects;     // membres typés de "data" (createWithObjects), null sinon
    bool logHistory;    // si true, candidat au HistLogger

    Json toJson() const;      // {event_raw, type, type_str, data}
    string toString() const;  // la forme plate url-encodée
};
```

`EventManager::createWithObjects()` ajoute à `data` des membres JSON typés, à côté des
chaînes de `evParams` : c'est ainsi qu'un device publie son objet `device` dans
`io_changed`. Le membre `event_raw` (`toString()`) et le `io_state` de l'historique ne
portent que les chaînes ; tout ce qui passe par `toJson()` reçoit aussi les membres typés :
le fil WS et `poll_listen`, le JSON brut de l'historique, et le processus Lua, dont le
décodeur aplatit un non-scalaire en chaîne vide. Un param encodé en chaîne JSON aurait
obligé chaque sérialiseur à savoir quelle clé décoder.

---

## IOChangeHub — abonnement synchrone par IO

**Fichier :** [src/bin/calaos_server/IOChangeHub.h](../src/bin/calaos_server/IOChangeHub.h)

Pour le code serveur qui doit réagir au changement d'un IO précis (un device
qui suit ses IOs liés), sans passer par l'`EventManager`, global, différé d'un
tour de boucle et réduit à des chaînes.

```cpp
IOChangeHub::Subscription sub =
    IOChangeHub::Instance().subscribe("io_12", [this](IOBase &io) {
        onSensor(io.get_value_double());
    });
```

- **Par id, pas par objet.** L'abonnement peut précéder la création de l'IO,
  survit à sa suppression et suit un nouvel IO créé sous le même id. Un IO
  renommé n'est plus vu sous l'ancien id.
- **Durée de vie.** `Subscription` est un handle RAII déplaçable : le callback
  est retiré quand il meurt. Le hub n'est jamais détruit, si bien qu'un handle
  détruit pendant la destruction des statiques reste sûr.
- **Où et dans quel ordre.** Le hub est appelé par `ListeRule::executeTrigger()`
  pour chaque `EmitSignalIO()`, **après** les règles du même déclencheur : les
  règles évaluent le même état qu'avant le hook, et le callback voit ce qu'elles
  viennent d'écrire. Les abonnés d'un id sont appelés dans l'ordre d'abonnement.
- **Ré-entrance.** Un IO écrit depuis un callback re-signale pendant la marche
  des règles : son déclencheur est mis dans `pendingTriggers`, comme celui d'une
  action de règle, puis traité en FIFO. Jamais de récursion.
- **État appris.** `ListeRule::NotifyStateSignal(id)` appelle les abonnés sans
  exécuter les règles (MQTT retenu, réponse à `topic_get`) ; pendant une marche,
  il suit la même file `pendingTriggers`.
- **État courant.** Le callback lit l'état **actuel** de l'IO, pas la valeur de
  l'écriture qui l'a déclenché : deux écritures mises en file donnent deux appels
  qui voient tous deux la dernière valeur.
- **Mutation pendant l'appel.** Un abonné retiré pendant la diffusion n'est plus
  appelé ; un abonné ajouté attend le changement suivant.
- **Suppression refusée.** `ListeRoom::deleteIO()`, comme `delete_io()` avec
  `del=true`, répond `false` (et journalise) tant que la marche des règles
  tourne, donc depuis tout callback : l'IO qui a lancé la cascade a encore son
  `set_value()` sur la pile. Un `Room::RemoveIO()` direct n'est pas gardé.
- **Coût.** Une recherche dans une table de hachage par déclencheur ; l'entrée
  d'un id disparaît avec son dernier abonné.

Mesuré par `tests/core/IOChangeHub_test`.

---

## HistLogger

**Fichier :** [src/bin/calaos_server/HistLogger.h](../src/bin/calaos_server/HistLogger.h)

Journalise les événements dans une base SQLite locale (`events.db` dans le
répertoire de cache).

Le filtre d'écriture est **beaucoup plus étroit** que la diffusion
([EventManager.cpp:61-98](../src/bin/calaos_server/EventManager.cpp)) : un
événement n'est journalisé que si

1. son type est `EventIOChanged`, **et**
2. ses paramètres contiennent la clé `state`, **et**
3. `logHistory` est vrai, **et**
4. l'IO existe encore et porte le paramètre `log_history == "true"`.

Autrement dit : les 17 autres types d'événements ne sont **jamais** journalisés.
La seule autre écriture en base vient de `ActionPush`, qui insère directement un
`HistEvent` de type 22 (voir plus haut).

```cpp
HistLogger::Instance().appendEvent(e);
```

Rétention : à chaque événement écrit, les événements datés d'avant le jour
`date('now', '-<history_keep_days> days')` (30 par défaut) sont supprimés, avec
les images de leurs notifications push. Cette date ne change qu'une fois par
jour (ou quand l'option change) et les nouveaux événements sont datés de
maintenant : la purge ne s'exécute donc que lorsque la date limite a bougé,
sans rien changer à ce qu'elle supprime. Elle passe par l'index
`events_created_at` (`created_at DESC, id`), qui sert aussi la lecture paginée.

Le thread SQLite répond à **toute** lecture, y compris quand SQLite lève une
exception : `success=false` et un message d'erreur, jamais de silence. Sa
connexion attend jusqu'à 2 s un verrou posé par un autre processus avant
d'échouer. Si la base est verrouillée au démarrage, la création de l'index et
la migration de `push_tokens` sont retentées à chaque requête jusqu'à réussir ;
un autre échec (disque en lecture seule) n'est pas retenté.

Consultable via l'API JSON : action/message `eventlog` → `buildJsonEventLog()`.
Voir [08_http_api.md](08_http_api.md) pour la forme de la réponse — c'est la
seule de l'API à contenir de vrais entiers JSON.

---

## DataLogger

**Fichier :** [src/bin/calaos_server/DataLogger.h](../src/bin/calaos_server/DataLogger.h)

Enregistre les valeurs des IOs dans le temps (pour graphes et statistiques).
Indépendant du HistLogger et de l'EventManager.

---

## NotifManager

**Fichier :** [src/bin/calaos_server/NotifManager.h](../src/bin/calaos_server/NotifManager.h)

Singleton pour l'envoi de notifications externes. **Il n'émet aucun
`CalaosEvent`** : une notification partie ne se voit pas sur le fil WebSocket.

### E-mail

```cpp
NotifManager::Instance().sendMailNotification(
    "Alarme détectée",              // sujet
    "Mouvement détecté en entrée",  // corps
    "user@example.com",             // destinataire (optionnel)
    "calaos@maison.local",          // expéditeur (optionnel)
    "/tmp/snapshot.jpg"             // pièce jointe (optionnelle)
);
```

L'envoi n'est **pas** fait en process : le corps est écrit dans un fichier
temporaire et le binaire **`calaos_mail`** est lancé avec `--from`, `--to`,
`--subject`, `--body` (et `--attach` le cas échéant)
([NotifManager.cpp:97-203](../src/bin/calaos_server/NotifManager.cpp)). C'est ce
binaire qui parle SMTP, via `libquickmail`
([src/bin/tools/calaos_mail.cpp](../src/bin/tools/calaos_mail.cpp),
[src/lib/libquickmail/](../src/lib/libquickmail/)).

Options de `local_config.xml` réellement lues :

| Clé | Lue par | Rôle |
|---|---|---|
| `notif/mail_sender` | NotifManager | expéditeur par défaut (repli : `calaos@localhost`) |
| `notif/mail_recipients` | NotifManager | destinataires par défaut — **sans elle, aucun mail n'est envoyé** |
| `smtp_debug` | NotifManager | passe `--verbose` à `calaos_mail` |
| `smtp_server`, `smtp_port` | calaos_mail | serveur SMTP |
| `smtp_auth`, `smtp_tls` | calaos_mail | authentification / TLS |
| `smtp_username`, `smtp_password` | calaos_mail | identifiants SMTP |

### Push (notifications mobiles)

```cpp
NotifManager::Instance().sendPushNotification(
    "Lumière allumée",   // message (défaut : "Calaos Notification" si vide)
    "uuid-de-l-evenement", // uuid d'un HistEvent portant l'image (optionnel)
    []() { /* callback envoi terminé */ }
);
```

Les tokens des appareils sont enregistrés via `JsonApi::registerPushToken()`
(action/message `register_push`, voir [08_http_api.md](08_http_api.md#register_push)),
qui exige `token` non vide et `hardware` valant exactement `android` ou `ios` —
sinon il renvoie `false` et l'API répond `{"success":"false"}`. Le champ optionnel
`push_format` (`notification` par défaut, ou `data`) est mémorisé par jeton.
Les tokens sont stockés dans la table `push_tokens` de la même base SQLite que
l'historique (`events.db`) ; la colonne `push_format` (entier, 0 = `notification`,
1 = `data`) est ajoutée au démarrage aux bases plus anciennes, leurs jetons
gardant le format `notification`. Si elle ne peut pas l'être (base verrouillée
ou en lecture seule), un avertissement est journalisé et tous les jetons sont lus
et enregistrés au format `notification` jusqu'à un prochain démarrage : le push
continue, sans message `data`. Aucun jeton n'est journalisé, ni en cas de
succès ni en cas d'erreur SQL (le SQL étendu par sqlite_modern_cpp contient les
valeurs liées et n'est jamais écrit).

La colonne `device_name` (texte, `''` par défaut) est ajoutée de la même façon :
c'est le nom choisi par l'app (`register_push`, champ `device_name`), nettoyé par
`JsonApi::printableText()` (au plus 64 points de code, sans caractère de contrôle,
bidi ni invisible). Un réenregistrement sans nom garde le nom connu. L'admin choisit
son téléphone approbateur par ce nom (`admin {approver_candidates}`, voir
[08_http_api.md](08_http_api.md#approbateurs-et-codes-push)). Un code push du daemon
ne va qu'à un seul jeton : `NotifManager::sendAdminCodeTo()`, qui retrouve le
jeton dans `push_tokens` (plateforme, format et clé) et ne poste que lui. La colonne `approver`
(entier, 0 par défaut, ajoutée avec `device_name`) marque le jeton d'un approbateur :
un réenregistrement n'en change alors ni le nom ni le format. La colonne `registered_at`
(texte) garde la date du premier enregistrement ; à sa création, les jetons existants
reçoivent leur `created_at`, la date de leur dernier enregistrement.

La colonne `push_key` (texte, `''` par défaut) garde la clé push de `register_push`
(64 hexadécimaux minuscules, validés par `JsonApi::pushKeyFromString()`, acceptée aussi
hors `secureTransport()` : `JsonApi::PushKeyNeedsSecureTransport`). Un enregistrement
sans clé valide garde la clé connue ; un approbateur prend sa première clé puis la garde, et
`approver_set` lui écrit la clé qui a scellé son code `approver_confirm`
(`AdminEvents::markApprover()`). La purge à 30 jours épargne les approbateurs.
Elle est ajoutée à part : une base où elle ne peut pas l'être (verrou, lecture seule)
garde ses noms et sert ses jetons sans clé, donc en texte hérité. Un jeton avec clé reçoit
l'avis et le code chiffré (`NotifManager::buildAdminCodeBody()`, nonce de `RAND_bytes`),
Android toujours en message data seul ; voir
[08_http_api.md](08_http_api.md#code-push-chiffré).

#### Requête envoyée à push.calaos.fr

`NotifManager::buildPushBody()` produit le corps posté à
`https://push.calaos.fr/api/push` (gorush 1.18.9, FCM HTTP v1) :
`{"notifications":[...]}`, avec au plus trois entrées, dans cet ordre :

| Entrée | Jetons | Contenu |
|---|---|---|
| iOS | `hardware=ios` (quel que soit le format) | `platform:1`, `message`, `topic`, `mutable_content:true` toujours, et avec une image `data.event_uuid` ; jamais de `badge` |
| Android `notification` | `hardware=android`, format `notification` | `platform:2`, `title`, `message`, `priority`, `sound`, `notification{title,body,sound}`, `data{title,body,message[,event_uuid]}` |
| Android `data` | `hardware=android`, format `data` | `platform:2`, `android{priority:"high"}`, `data{title,body,message[,event_uuid]}` — rien d'autre |

Les entrées Android sont inchangées octet pour octet par rapport aux versions
précédentes (épinglées par `tests/core/PushPayload_test.cpp`).

iOS : `mutable_content` est posé sur toute notification, avec ou sans image,
car iOS n'exécute l'extension de service de l'app (`PushNotif`, qui calcule la
pastille de l'icône) que pour les notifications `mutable-content`. gorush
v1.18.9 ne lit que la clé `mutable_content` (`notify/notification.go:78`, tag
JSON ; appliquée par `payload.MutableContent()` à
`notify/notification_apns.go:359-360`) : l'ancienne clé `mutable-content`
n'était lue par rien et a été retirée. Le serveur n'envoie pas de `badge`.
Sans `event_uuid`, l'extension rend la notification inchangée ; titre et
corps viennent de `message` (`notification_apns.go:350-352`).

Pourquoi l'entrée `data` ne porte rien d'autre, d'après le source de gorush
v1.18.9 (`notify/notification.go`, `notify/notification_fcm.go`,
`GetAndroidNotification()`) :

- `title`, `message` et `image` remplissent `messaging.Notification` ; un
  `notification` explicite (champ `json:"notification"`) aussi. Avec une
  notification, Android affiche le message lui-même quand l'app est en
  arrière-plan ou tuée, sans appeler `onMessageReceived()`.
- `sound` (chaîne) crée un `AndroidConfig.Notification` : à proscrire aussi.
- `priority` à la racine n'est **pas** reporté sur le message Android ; la
  priorité de livraison FCM passe par `android` (`json:"android"`, un
  `messaging.AndroidConfig` de firebase-admin-go v4.14.1 dont le champ est
  `priority`, `"normal"` ou `"high"`). Sans elle, un message data est retardé
  en mode Doze.
- `data` (`json:"data"`) est copié dans `Message.Data` ; une valeur non chaîne
  serait sérialisée en JSON, d'où des valeurs toutes en chaînes.

#### Format `data` (Android)

Ce que reçoit l'app dans `RemoteMessage.getData()` (une `Map<String,String>`) :

```json
{
  "title": "Calaos",
  "body": "Mouvement détecté !",
  "message": "Mouvement détecté !",
  "event_uuid": "8c3e1f8e-1b7d-4b8a-9b5e-2f6a1d0c7e44"
}
```

| Clé | Type | Présence | Sens |
|---|---|---|---|
| `title` | chaîne | toujours | `Calaos` |
| `body` | chaîne | toujours | texte de la notification (`Calaos Notification` si la règle n'en a pas) |
| `message` | chaîne | toujours | identique à `body` |
| `event_uuid` | chaîne | seulement si la notification a une image | uuid de l'événement d'historique |

Message envoyé en priorité FCM `high`, sans bloc `notification` :
`onMessageReceived()` est appelé au premier plan comme en arrière-plan, et
**l'app doit construire et afficher la notification elle-même**. Avec
`event_uuid`, elle récupère l'image comme l'extension iOS : `eventlog` avec
`"uuid": <event_uuid>` → `pic_uid` de l'événement, puis `event_picture` avec ce
`pic_uid` (octets JPEG, HTTP uniquement, voir [08_http_api.md](08_http_api.md)).
Sans `event_uuid`, il n'y a pas d'image.

Limites FCM à connaître côté app :

- **Afficher une notification à chaque message.** FCM peut rétrograder un
  message data de priorité `high` en `normal` quand l'app reçoit des messages
  haute priorité sans afficher de notification visible ; les suivants sont alors
  retardés en mode Doze.
- **Rien après un arrêt forcé.** Une app arrêtée de force (Paramètres → Forcer
  l'arrêt, ou certains gestionnaires de batterie constructeurs) ne reçoit plus
  aucun message FCM, data ou notification, jusqu'à ce que l'utilisateur la
  relance.

L'option `notif_development` de `local_config.xml` bascule les notifications iOS
en environnement de développement
([NotifManager.cpp](../src/bin/calaos_server/NotifManager.cpp), `sendPushNotification()`).

---

## Intégration dans les règles

Les notifications sont déclenchées par les actions de règles :

- `ActionMail` → `NotifManager::sendMailNotification()`
  ([ActionMail.cpp:89](../src/bin/calaos_server/Rules/ActionMail.cpp))
- `ActionPush` → `NotifManager::sendPushNotification()`
  ([ActionPush.cpp:124](../src/bin/calaos_server/Rules/ActionPush.cpp))
- `ActionTouchscreen` → émet l'événement `touchscreen_camera_request`
  ([ActionTouchscreen.cpp:49](../src/bin/calaos_server/Rules/ActionTouchscreen.cpp))

Forme XML réelle d'une action push, dérivée de `SaveToXml()`
([ActionPush.cpp:150-158](../src/bin/calaos_server/Rules/ActionPush.cpp)) — le
message est le **texte** du nœud, et l'image est un **attribut** `attachment` :

```xml
<calaos:action type="push">
  <calaos:push attachment="id-cam-entree"><![CDATA[Mouvement détecté !]]></calaos:push>
</calaos:action>
```

Quand `attachment` est renseigné, une image est capturée avant l'envoi, stockée
sous un `pic_uid`, et le push transporte l'uuid de l'événement d'historique
correspondant ; l'image se récupère ensuite en HTTP par
`action: "event_picture"` avec ce `pic_uid` (voir
[08_http_api.md](08_http_api.md)).

Enfin, deux émetteurs n'utilisent **aucune** règle :

- `IOBase` envoie des notifications de batterie faible et de perte de connexion
  ([IOBase.cpp:249-335](../src/bin/calaos_server/IOBase.cpp)) ;
- `Config` envoie **une** alerte mail + push groupée `CONFIG_ALERT_DELAY_SEC`
  après le démarrage ([CalaosConfig.cpp:231, 232-256](../src/bin/calaos_server/CalaosConfig.cpp)).
  Elle est différée à dessein : `LoadConfigIO()` / `LoadConfigRule()` tournent
  **avant** la boucle d'événements, où l'infrastructure de notification n'est pas
  encore utilisable. Ce canal porte deux causes distinctes sous le même sujet
  `Calaos: configuration problem detected` — la **restauration d'un fichier de
  configuration corrompu** (T2.4) et les **règles désactivées** faute d'un IO
  (E4.2e). Quand une règle désactivée est une étape de scénario, le corps de
  l'alerte ajoute que le scénario **restera désactivé même une fois l'IO revenu**
  et qu'il faut `autoscenario reenable`
  ([CalaosConfig.cpp:539-542](../src/bin/calaos_server/CalaosConfig.cpp)). Ces
  alertes ne produisent **aucun** `CalaosEvent` : elles ne se voient pas sur le
  fil WebSocket.
