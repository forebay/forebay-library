It also keeps each provider's accounts and knows how long one has to wait after a limit. The proxies call it for every
decision and only pass the data around themselves.

## Part of

- **spisor** installs and runs plugins for AI tools; its program `spisor-host` is in
  [spisor/library](https://github.com/spisor/library).
- **forebay** is the AI proxy built on it. [claude-code-proxy](https://github.com/forebay/claude-code-proxy) and
  [opencode-proxy](https://github.com/forebay/opencode-proxy) use this library.

## State

This version is not released, and nobody has it installed yet. The release v0.1.2 on GitHub is older and holds other
code.

## Build and test

You need CMake, a C compiler and [naula](https://github.com/naula/naula), which checks out the other repositories at the
commits `repo.json` names.

```
naula siblings
cmake -S . -B build
cmake --build build --config Debug
ctest --test-dir build --output-on-failure -C Debug
```

## Reference

The rest is for people who work on this repository or build on it.

## What this is

The forebay ecosystem's C library, `forebay-library`. `library.json` declares it in the weivel standard's
format, `forebay-library` 0.8.0, with seven services, `forebay.flow.0`, `forebay.accounts`, `anthropic`, `openai`, `responses`, `gemini` and `forebay.pages.0`, each a
definition, and names `forebay_contracts`, the exported function answering the text that describes them. The function that
text names for each (`forebay_routing_definition_of`, `forebay_accounts_definition_of`, `forebay_anthropic_definition_of`,
`forebay_openai_definition_of`, `forebay_responses_definition_of`, `forebay_gemini_definition_of`, `forebay_pages_definition_of`)
answers a static C struct that begins with its `size`, then the provider's `context`, then one function pointer
per operation and one release per kind of answer, living until the library is unloaded. The structs are declared
in `include/forebay/routing.h`, `include/forebay/accounts.h`, `include/forebay/anthropic.h` and
`include/forebay/openai.h`, `include/forebay/responses.h`, `include/forebay/gemini.h` and `include/forebay/pages.h`, which document every operation, what it takes
and answers, and every refusal; this file says what they decide. No JSON crosses the boundary. The reply kinds both
`routing` and `anthropic` answer with are `include/forebay/reply.h`'s.

`library.json` also declares one contract, a definition this library describes and does not implement:
`forebay.connector`, which the text describes from `include/forebay/connector.h`. A connector, the plugin that reaches a provider, implements it: `models` answers the
provider's catalog entry (its models with their limits and what a request to each may hold, its ranking and its default model, and the client's headers it
depends on, the only ones a proxy hands it), `handle` serves an IR request as a whole response, an upstream
failure, a stream or the message of a call that got no upstream response (which a proxy reports to `step` as thrown), and
`next` reads that stream event by event to its end or to the message of its failure. `cancel`, from any thread, ends the
call a `handle` argument's `token` named: its upstream request and the stream it answered, so a waiting `next` soon
returns a failure. The token is valid until that stream is released, or until `handle` returns when it answers none; after
that, and for an unknown token, a cancel does nothing. `cancel_next` does the same under a name of its own, since a call that
runs is ended by one operation that names it: when a consumer's process dies, the wire engine runs `cancel` for a waiting
`handle` and `cancel_next` for a waiting `next`, so nobody works on an answer nobody reads. `models`, `handle` and `next` may block. Every header that includes `definition.h` declares a definition: with a
`forebay_<id>_definition_of` getter it is a service, and without one it is the contract `forebay.<id>`.

Every enum of a header says what a reader does with a value added after it, so a new one is a revision and no break. What holds
content is never passed over: a block of an unknown kind is refused by name, and who writes one hands it as `unknown` with its
`raw` to a reader that may not know it. A stream event of an unknown kind is passed over, since a newer kind may carry no content.
An answer or a stream step of an unknown kind counts as failed.

What a connector lists, a model and an account, stands in `include/forebay/listing.h`, frozen with the contract; `forebay.flow.0`
may change and only reads it.

An operation takes the `context` and, when it reads anything, a size-prefixed argument struct; it fills the
caller's empty answer, or the consumer's empty handle for an operation opening one, or, when it refuses, the
caller's `spisor_refusal`, and answers a `spisor_status`, both from `spisor/library`'s
`spisor/status.h`. A size-prefixed struct is read only up to its `size` and only grows at its end; an array
element has no size and never changes, so more about one arrives as a further array beside it. Text handed in is NUL-terminated UTF-8 borrowed for the call, and what an
answer points at is the library's until the release for its kind. Data whose shape belongs to someone else (a
user's settings record, an account, a quota reading) crosses as a `spisor_value`. The operations read nothing of
the process they run in: time, randomness and every path arrive as arguments. Names are the operations' own,
in snake case.

## The routing service

`routing` holds the decisions of basekit's model map and router. The profile members it reads are
`forebay_routing_profile`, with the default token limits of a model that gives none, the providers' models a
catalog of `forebay_catalog_model` (each with its limits when it has them) and each provider's default model, and the
model map a slot per tier and the default, each served by `forebay_assignment`s (`provider`, `model`, `name`,
`derived`).

| operation | decides |
| --- | --- |
| `tiers` | the tiers: `tier_regex` group 1 over the tier source's ranking, ordered by `tier_order`, unknown last |
| `model_map` | the map stored in the user's settings, every entry kept in the user's order, one that is no longer offered too, and which slots nobody set another one's chain serves; every stored slot stays, one no tier names too, found whatever the case of its letters; a stored map of any shape but spisor/library's `include/spisor/model_map.h` (an object of tiers to lists of `{provider, model, name?}`) is refused naming the slot at fault, never reshaped, and so is a slot no id can be matched to: one with no name, with a space at an end, stored twice in two cases, or under a `$routing.` name |
| `resolve` | the chain and its notices for a requested model: a picked id goes to the model itself and what the user put behind it in the first slot that holds it, and to nobody once it is not offered; a name of the application's own goes to the filled slot whose name it contains (the longest name first), then to the default |
| `outcome` | whether a response was rate limited (on 429) and its reset: the retry hint in milliseconds when given, else the `retry-after` header in seconds |
| `step` | the next thing a proxy plugin does for one request, the log lines to write, and the walk to hand back with the report of what happened |
| `pass_through` | the target (the request path appended to the upstream's origin and path, trailing slashes dropped) and the request headers without the hop-by-hop set, `host` and `content-length`, and without an `authorization` equal to the placeholder, then `host` set (with the port only when the upstream names one). `authorization`, `cookie` and the key headers the argument names are answered apart, as `secret_headers`, for the sender to keep out of every log and error text. No length is answered, since the sender sets it from the bytes it sends, and `sends_body` is 0 for a GET or a HEAD, whose body is left out because it means nothing to a server; a relative, non-http(s) or userinfo-carrying upstream, and a path not starting with `/`, are refused |
| `reply_headers` | the reply headers without the hop-by-hop set, and for a rewritten body also without `content-encoding` and `content-length` |
| `keep_headers` | which headers of a reply, of those the caller names, a record file keeps, with the time the reply came; see below |
| `servers_open`, `keep_servers` | the record of who served each model last, which steps read and add to in memory, and what of it a file keeps for the next start and other hosts; see below |
| `kept_headers` | what such a file tells, for a page: every kept header with its value, its time and whether it is a number, other JSON or unreadable, that nothing is known, or that the file cannot be read |
| `arrival` | refuse (with a 403 `proxyError` reply) when an `origin` header is present, whatever its value, or `host`, ignoring case, is neither `127.0.0.1:<port>` nor `localhost:<port>`; else health (200, `text/plain`, `ok`) for the path `/health` without its query; else, when the host hands a `secret`, refuse the same way unless it is the first part of the path, compared in constant time; else route, with the `path` left without the secret. No answer names the secret or a path that was refused |
| `limits` | the largest request body, the 413 `proxyError` reply for a larger one (its kind, status and message), the wait for providers' models at a start or a request finding no model (a host reads it from `catalog`'s ask), the least time between that request's asks (`catalog`'s alone, never a host's), and the interval of the periodic refresh |
| `port` | the port and the loopback address for an integer 1 to 65535; else a refusal that the setting is no port, or, given a listen failure, that the port cannot be listened on |
| `failure` | the reply: for an unreachable upstream a 502 `proxyError` naming the upstream's origin (scheme, host and port) and the detail, an unusable upstream refused as `pass_through` refuses it; for a failed request a 500 `proxyError` whose message is the detail, with a `warn` line `a request failed: <detail>` |
| `model_entries` | every model the catalog serves, with the id it is asked for by, its name (the id when the catalog names none), whose model it is (`entry_sources`) and each limit the model's or the profile's default; the tier members are not read, so a profile with no tiers lists every model |
| `catalog` | what a host does about an event of its providers' catalog, so it keeps only the timers, the asks and the models: a change always starts a new round, superseding an open one: a change of providers (their ordered list, a reordering included), and a read whose list changed, ask every provider within `limits`' budget whether or not a round is open, but one that owes an earlier round its answer, whose answer counts while the latest round waits for it: a provider that asks its vendor may take longer than the rounds are apart, and is asked again only once its ask is a minute old, or once its answer came, a malformed one counting as failed; so a provider logged out while it owed an answer is offered with its old models, each request then failing with its own error, until a request finds no model or the next period; a late answer of a provider the new round does not offer is dropped; every request that wants the catalog sends a read, which otherwise waits while a round is open and else reads the catalog as it stands; the periodic refresh asks unless a round is open, which it waits for; a request finding no model does the same, but asks nothing within `limits`' interval of the last round's start; a failed ask keeps the provider's last models with the `warn` line `a provider answered no models: <message>`; the model map is derived over the answers kept as a round starts and at each answer, so what an open round reads is the user's slots over the answers so far; a failure that is dropped is still warned; a request that waits reads the catalog only after the round's close; a failed derivation, which then fails always, leaves no map, with once the `warn` line `the model map could not be derived, so every model is refused: <message>` |
| `notices` | whether a host shows a step's notice: a ledger the host opens and may ask from any thread answers a notice of one kind for one model as due at most once in 60000 milliseconds of the host's clock, recording it when due, and as due again when that clock went back past its record; it keeps 256 kinds and models, forgetting the earliest, and a notice it cannot record is not due |

A refusal answers REFUSED with the refusal saying what to repair. Windows has no `regcomp`, so one matcher
serves every platform: `^ $`, literals, `.`, classes, `\d \w \s`, `* + ?` on one atom and at most one
capture group. A pattern using anything else is refused naming the construct. `notices` lists
`healed` when the chain is a copy the user did not choose for the name asked for. A model `unserved_model_pattern` matches counts as not offered, since the
profile never serves it.
`step` walks a request's chain without ever calling into the plugin: the plugin performs each step,
reports what happened, and hands back the walk it was given, an opaque `forebay_walk` the library owns, present
exactly when a report is expected. A walk never changes once answered, so it may be handed back more than once
and from any thread, and `release_walk` frees it only after every step it was handed to has returned. A step is pass through (the request decoded as a pass-through, or a bare session, below),
refresh models (the call was not `refreshed`, and nothing that runs serves the model and more may be found, or an open round
still asks a provider whose first answer may change by whom it is served), answer here (what the proxy answers itself), estimate
tokens (a count of tokens for a model that is served, no provider's contract having one), call provider (`provider`, `model`,
and `output`, the model's output limit from its catalog entry or else the profile's `default_output`, which a
request naming no maximum takes, since Anthropic's format requires one), end stream (an IR error `event` to write after a stream failed past its first byte), reply or done.
A reply is `proxyError` 502 once every entry failed, or `apiError` 503 when nothing serves the model after a
refresh, or when no provider that would serve it runs, naming them and, for one the user switched off, how to switch it on, or an invalid request 400 for a prompt no provider takes, each with a `message` the wire format encodes; provider failure (`status`, and the `headers`
`reply_headers` answers for a rewritten body, `retry-after` replaced by the wait the report names, in whole
seconds rounded up, when it names one) when a provider fails and no later entry may answer for it, sent with the
failure's own body; or rate limited (`headers`, its reset) in place of the 502 once any entry was rate
limited, carrying the headers and the reset of the entry that answers again first. A report is
`response`, `streamed`, stream failed (`after_bytes`, `message`), `thrown` (`message`) or `failure`
(`status`, `headers`, `retry_after_milliseconds`, `now`, read as `outcome` reads them); a stream failing
before its first byte, a thrown call or a rate-limited failure falls to the next entry, and so does, while a later entry can
answer, a provider's 401, 402, 403, 410, 502, 503, 504 or 529: a refused key, a paused endpoint, a model that went. A 400 or
a 500 stays the client's. A refused key is told in the notice `key_refused`, and with nobody behind it is a 503 that says so,
never the provider's 401: a client that sent a login of its own would take that one for refused and renew it. **A 401 is a refused key
and a 403 a refused request**, as often a model, a region or a text the account may not have: with nobody behind it that is a 503
too, which gives the reason in the vendor's own words, and no key is called refused. A 410 with nobody behind it answers refresh
models once, which the host has the catalog know of first (`MODEL_GONE`), and a model that is then not listed any more is an
error that names it.
**A request goes on along the map as it is after each target, and asks no target twice.** The host reads the catalog again once
one failed and hands every later step the map, so what the user took out meanwhile, their own login above all, gets nothing,
and what they put in may be asked. The walk names what it asked and goes on over a refresh: after a 504 a vendor may have done
the work, so a second call could be paid for twice. A target the host did not ask is reported as `unasked` with the reason,
which a 503 repeats when nobody is left. An entry whose
provider is not in `providers` is skipped and logged, never called.
**A limit that ends within five seconds is waited out**, once a request, by a step of its own (`FOREBAY_STEP_WAIT`), after which
the same account is asked again if the map still holds the target. Another account or model has the whole conversation to read anew, which costs the user more. A longer limit
is left at once, and the first account serves again as soon as it is over.
**Before a provider's 401, 402, 403 or 429 counts for its entry, its other accounts are asked.** Such a failure names the
`account` it happened on, as the provider answered it. The step then answers list accounts (`provider`, `model`), once an
entry, the host reports what the provider's `accounts` operation answers (`FOREBAY_REPORT_ACCOUNTS`), and call provider names
the `account` to serve on: the next available one in the provider's order, which is the user's, each once a request. There is
no other strategy here, and no other fault moves to the next account, since a vendor that is down is down for all of them.
With none left the last failure counts for the entry as above, but when it is an account's own fault too and another account is
limited, the entry counts as limited until the first of them frees, one that was not asked included. A vendor down for a moment
or a model that went keeps its own answer. The user is told nothing of a switch but of a refused key, which `key_refused` names
the account of whoever answers then; the log names both accounts, and for every request the one that served. A step also answers the `notices` an
application may show its user, each its kind, the model the request asked for and one plain sentence: `healed`
as the first step's resolve lists it, `fallback` when an entry after the first served,
`provider_changed` when another provider serves a model the user mapped to none than did before, with the step that calls the
only provider there is, else once one answered, and `rate_limited`
when the request is refused as rate limited. A step answering refresh models raises no resolve
notice, since the refresh may find the model offered; `healed` says that the default stands in for a slot nobody set, and is not
raised when the model serving is the one the request names.
**While the user has chosen no model, the application's own login answers, whoever runs, where the host can send there.** A
message and a count go to it as if every model were set to it, a batch when every model in it is the service's own, and what
the proxy else answers itself goes up too. No provider is called, waited for or named. A window that sends no login, or asks
for a model by a provider's name, is refused with a 503 that says no model is chosen and how to choose one. A catalog says
that nothing is chosen with the slot `$routing.unchosen`, which holds why where that cannot be told: settings that cannot be
read or hold a map of another shape are never taken for no choice, as the user may just have made one, so every prompt is
then a 503 but in a session of no provider at all, where it can be meant for nobody else. A choice made before stands as long
as the settings cannot be read. A request on its way to a provider never goes on to the login because the user takes the
choice back meanwhile, and the reply that ends it tells the client not to repeat it, since the repeated one would be a request
nothing is chosen for. An answer that breaks off after its first event can carry no such word, and a
request repeated after a failure that was handed on while the choice still stood is a new one to every rule here. A host without `own_service` goes on as below.

**Else a prompt goes upstream only from a bare session: the user mapped no model, and no provider runs, was offered without
answering, or left since the catalog was opened, and the host says that the session was to run none.** A step answers ask
session before it sends one there and before it refuses a model nothing serves; the host then hands the same step the
providers the session was to run, each serving, awaited, or neither, with one line why (`forebay_session_plan`). One that
is awaited makes a 503 another try may end, one that will not come or a session that cannot be told one that only the
user can, and one enabled for the next session alone keeps no prompt but is named. In any other the upstream
is a vendor the user may not have chosen for it, so a model no running provider serves is a 503: one sentence that names
the provider, says why it is not there and what the user can do in that place, which is to close every window and start
again, and for a model mapped to a provider the session was never to run, to map another, which counts from the next prompt, or
to enable that one.
Routing's own fallback comes first, the chain's other entries and a default that runs. A provider that has not answered
which models it serves is told apart from one that does not run, after one refresh, by the answer's words; it has no name
before its first answer, which is where the contract gives one, so without a slot the answer names none. While the stored
map cannot be read every prompt is a 503 saying why, but for the session of no provider above.
**A model the user set to their own login goes to the application's own service**, whatever else the session holds: a target
`{"ownLogin": true}` in the map, an assignment without provider and model here. The host tells in `own_service` what the
request came with, from which the step tells whether the application sent a login; no answer, walk or log holds it. The
step then answers call own service, and the bytes go up as they came (`pass_through`), so only a model that
`native_model_pattern` matches is sent there. 402, 403, 429, 502, 503, 504, 529 and a service that cannot be reached
let the next entry answer while its provider runs; with nobody left, and at any other status from 400 on, the step answers
answer own service, and the client gets the held answer as it came. **A window opened without the login cannot use it**, as its
application sends none or asks by a slot's name: the next target answers and the notice `login_missing` says so; with nobody
behind it the 503 says to open a new window. A 401 is handed
to the client first, which can renew its login; once it had that chance (`refused_at`) the next entry answers and the notice `login_refused` tells
the user. A 429 to a message that names its reset is answered as `rest_until`, which the
host hands back with later requests for the model, so the login is passed over until then while another entry can answer.
A provider's model beside the login gets `most_output`, since the application measures its replies for its own model: a
maximum above it is lowered.
The default slot takes the login over only when the user put it first in the first filled slot; behind a provider it is that
model's alone, and a model before it that is gone does not move it up. A count goes the same way, and a batch when every model in
it is set there.
**Who answers a prompt:**
1. A model you chose answers itself, whether you set it in the interface or picked it in the application's own list.
2. If it cannot answer, only the models you put behind it are asked, in your order.
3. If none of them can, or your model is not offered any more, you get an error that names it and says how to choose another.
4. What the application asks for by itself, such as a small model for work in the background, goes to what you chose for that
   name, else to your default, else to the first model you chose.
5. No other model gets your prompt because its name is similar or it comes from the same provider.

An application may keep a picked model for its new windows too, so a refusal of one says to pick another where it was picked,
with the words the host hands in `pick_model`; the interface cannot change it.

An id is one the application asks by itself when it is the name of a slot or of a tier in `tier_order` or `tier_fallback`, or
`native_model_pattern` matches it, also when a provider lists a model of that very id; any other id was picked and is matched
whole. A picked model that stands in one of the user's orders belongs to the provider it was chosen at: another that offers the
same id is not asked in its place. The application's own login answers no picked model. A provider is asked only for a model it
lists, whatever plugin has its name, so a target that is gone, mistyped or taken out during the request is passed over like one
that does not run. One provider name may stand for several vendors, which is why nothing of the same provider stands in. While a
provider is still asked for its models, a chosen one nobody lists yet waits once for that round.
**A session follows a changed model map**: a host hands `catalog_event` the settings as they are now with every read, and one
that differs from the last starts a round and is derived at once. Settings no map can be derived from are passed over with
one warning, the last map staying. Only the map may change so: the profile is the one the catalog was opened with. A map that
names a model its provider has not listed, as one added a moment ago, has every request wait once for the round the change
started (`$routing.ahead`) before the model counts as gone.
**Two plugins that answer one provider name share it**: their models are listed together and each is asked for what it alone offers. Which plugin offers what the host tells apart, and it
asks neither for a model both offer. A model neither lists is asked of nobody, also while one of them has not answered. One that both offer goes to the first that
answered until the other has answered too: only a map that names the plugin beside the provider will tell them apart (S-232).
**An application that shortens a conversation by the size it is told reads `served_entries`**: each model with the smallest
window and output limit of every target its chain holds, so none of them is sent more than it takes. They follow a changed
map. The user's own login counts for none of it, a size nobody states as the profile's default, and a provider that left with
what it stated last, so switching one off shrinks nothing. A model its provider is there without offering counts for nothing, as it is asked for nothing. An application that is told each target's own size reads `entries`.
**A 503 only the user can end carries `x-should-retry: false`**, since the clients of Anthropic and OpenAI else repeat it
for over a minute without a word. One whose provider has not answered yet does not, until each such provider is silent.
**A model whose provider answered waits for no other**: one the user's slot serves, once every provider of its chain runs,
and one asked for by its full id. A slot nobody set waits for the open round, since the answer may bring the model asked for
itself; what then stands in is told with its provider's name, also where its model is the one asked for.
**A plain id no slot holds is never sent while another provider may still answer** that it offers the model too: after one wait
the prompt is refused until each such provider has answered, failed or is silent, unless the one that offers it served it last,
which answers it whoever else does. The refusal names the full id that is sure only
where the host says in `takes_model_id` that the application takes an id its own list does not hold; elsewhere it says to try again.
A count of such an id is estimated meanwhile, as it goes to nobody. Past one
that failed or is silent the prompt is served, and the notice `provider_unsure` and the log say by whom, so one broken provider
does not block every plain id.
**A model two providers offer is listed for each under its full id**, `<provider>:<model>`, and named `<name> (<provider>)`; one
that a single provider offers keeps its own id. A model's own id that two providers offer goes by the user's slots when one
holds it; else the running one of them that served it last answers, as the record in `servers` says. Without such a record no provider is
asked, and the refusal names the ids to pick from, since the first in order may be a vendor the user never chose. So it is where
two slots hold it at different providers, but not where one slot has the second behind the first. A stored own id thus stops
working on the day a second provider offers the model only where no answer to it was kept, or while the one that served it does
not run. A slot names a model by its provider and its own id, never by the full one.
**A full id always means its provider**, whether it is listed or not and whoever comes or leaves; only what the user put behind
that very model in a slot answers in its place. An id is a full one when what stands before its first colon names a provider that
answered or left, whatever model of another has that very id: such a model is listed under its own full id alone. Before a name
of the application's own is served by a slot, a provider in a slot or in the session's plan counts too, for which the step asks
the plan, and while one has not answered, any name with a colon may be that one's and is refused. A provider's name holds no `:`,
which ends it in a full id, and no `/`, which parts the ids of applications: an answer that names one so is refused.
**A model asked for by its own id stays with the provider that served it**, across every restart. The host opens a record with `servers_open`
and hands it to every step in `servers`: a step reads there which provider answered each such id last, with the `plugin` a report names,
by which the session's plan knows a provider that has not told its name yet, and adds what it learns, which its answer tells in
`learned`. A step touches no disk, since it runs where every request waits. `keep_servers`, an operation of its own marked blocking,
writes what was learned into a file of the host's own and takes in what the file says: once before the first step, again when a
step asks for it, and after each request, one call at a time. **A step asks for the file (`FOREBAY_STEP_READ_SERVERS`) only while it was never
read and could change whom the model goes to**: several providers offer it and no slot decides, or one does and the session has another
that the user did not switch off, whoever runs. The host says in `servers_awaited` that it waited, and how long is its own choice. **So a host knows what another one over the same file learned as soon as its first call after that has read
it**, with the prompt after the next one at the latest while it can read the file, and until then goes by what it knew. What it
learned itself counts at once and before what the file says, until it is written. **Each choice carries the time of its answer, and the
newer one stays**, whichever host writes last. A time may stand up to a minute too early, since the same provider is not written again
within one, and one more than ten minutes ahead of the clock counts as unknown. While that provider is down, starting or silent and
another offers the id, the prompt is refused naming both; a retry can help only while it may still come. It does not hold the id
once the user switched it off or removed it, which the plan says (`is_switched_off`, `is_unwanted`, or no entry), nor once it
answered without the model. Then the next provider serves, and the step says so in the log and as the notice
`provider_changed`. A slot in the model map or the full id names a provider itself, so neither is held, and a count of tokens is
estimated in place of a refusal. A file that cannot be opened is never
written over. At the start it leaves the record empty and later as it was; the answer of `keep_servers` says so for the log. A step that
ran before the file could be read marks what it chose (`is_unread`), and that never replaces a choice in the file. A damaged file is
replaced with the next answer. A record may be released while a call that has begun to run still keeps it: that call frees it when it ends.
The file is locked only to change what it says, and for a tenth of a second at most: what could not be written is tried
again by the next call.
**A caller that names headers has them kept for a page to show**, such as what a service tells of a login's limits. `keep_headers` keeps
those alone, never a credential, and asks nobody for anything: what no reply told is not known. It is its own operation, marked
blocking, because it waits for the disk and `reply_headers` runs where a reply waits; a caller hands the reply on meanwhile, and what
could not be written is a sentence for its log. It makes one call at a time, as a file another program holds keeps each for seconds. The file is written when a value changed or a time is a minute old, as a whole and
under its lock, and an older reply never replaces a newer one. **It holds the figures of one login and cannot say whose**: a door, one
running caller, is told by a text it drew at random, and a login by how many followed each other at that door. The first figures of
another login or another door replace the whole record; a good reply without any does so only on another login of the same door, since
a door that began since cannot know which login the record is of. With two doors on two logins the record is the one's that answered last.

So a host waits for no round before a first step, which says when it must. What a step reads this from are slots `catalog_read` answers after
the map's, which serve no request: `$routing.gone` (the models of each provider that left, until one of its name answers
again), `$routing.unanswered`, whose one assignment says `asking` while an open round asks
such a provider, `late` while its answer is due though the round closed, and `silent` once each was first asked 10 seconds ago or more, and `$routing.unreadable`. A host hands the slots on as they come and says in `operation`
what the request is: a message, a count of tokens, or another prompt, as a batch is, which only a bare session lets pass, or what the
proxy answers itself, a listing of models or a body it cannot read, which a bare session sends upstream too. A
catalog whose implementations are none, at its first event or after the last one left, warns once that no provider runs.
The step argument gives the settings file the 503 names and the command that opens the interface. The hop-by-hop set is one policy for both directions: `connection`, `keep-alive`, `proxy-connection`,
`transfer-encoding`, `upgrade`, `te`, `trailer`, every name starting `proxy-` and every name the `connection`
header lists, all compared ignoring case.
`test/vectors/routing/` holds the vectors, each from a basekit test, a rule of `ModelMap.java` or
`Router.java`, or a proxy plugin's profile (`model-entries-*`, OpenCode's); `routing_step_test` drives `step` call by call.
The vectors are JSON test data, turned into the definition's structs by a test-only reader that no shipped
binary links; a vector naming `"status": 1` is a call the definition refuses as MALFORMED.

## The accounts service

`accounts` holds the account selection, health reporting, backoff and store of basekit's `AccountManager` as
operations a connector calls once per attempt; the attempt loop, the network and every
token stay in the provider. Every store function takes `store`, the path of the provider's `accounts.json`
(its `ctx.paths.state`). The file is `{ format: 1, accounts, activeIndex, activeIndexByLane }`, one pool per
provider. Time and randomness are arguments (`now`, `random` in [0, 1)). A file that states another `format` was written by
a newer version: every operation, `list` among them, refuses it and leaves it as it is.

| operation | answer |
| --- | --- |
| `list` | the accounts; a missing or unreadable store lists as empty |
| `upsert` | whether the account was added, updated or unchanged, matched by `id`, members the store does not know kept, compared with key order ignored and array order kept |
| `remove` | whether an account was removed |
| `acquire` | the claimed account's `id` and whether it is available now, after writing the cursor and `lastUsed` (not available, with its time, when hybrid claimed the soonest-free account while every account is cooling), else none and the next time any account frees, when one ever does; round-robin, sticky, hybrid, and any other strategy as hybrid; with an `id` that account alone, available or none with the time it frees, by no strategy and moving no cursor |
| `report` | whether a success, a rate limit (its reset, else the backoff), an error, a disable (with its reason) or a quota reading changed the store |
| `token_expired` | whether a token has no expiry or expires within the skew of now, 60000 ms by default |
| `has_capacity` | whether any pool has a remaining fraction above 0 |

Backoff is `floor(raw / 2 + random * raw / 2)` with `raw = min(maxMilliseconds, baseMilliseconds * 2^attempt)`;
`random` defaults to 0.5. An `error` on a lane that holds an active reset changes nothing, and no report shortens a cooldown already running, a success among them, since it can only be of a request sent before the limit, and a
`rate-limited` report with no lane becomes an account-wide cooldown, because selection only reads a lane's
reset for a named lane.

Tokens never reach the store: `upsert` refuses an account, and `report` refuses a quota reading, carrying a member named exactly `access`, `refresh`, `accessToken`, `refreshToken`, `idToken` or `apiKey` (case-sensitive, at any depth), before any copy of it exists; quota members such as `tokensRemaining` are stored. Every read-modify-write holds
`<store>.lock`, the OS file lock the runtime's registry takes, once, and the file is replaced atomically, so
two processes sharing one store lose no update. The store stays a JSON file, its format above; one that is not a JSON object answers a refusal and is
never overwritten. `test/vectors/accounts/` holds the vectors; `before` and `after` are the store, and `then`
chains further calls against it.

## The anthropic service

`anthropic` translates the Anthropic Messages wire format to and from the IR of `include/forebay/ir.h`, the port of
`anthropic-translator`. The wire body is the one place JSON is read and written: an operation takes bytes and answers
IR structs, or takes IR structs and answers bytes, and the IR crosses the definition as C structs, never as JSON.
Every body and every stream's text an encoder writes is answered as `forebay_anthropic_body_answer` and freed by the
one `release_body`.

| operation | does |
| --- | --- |
| `decode_request` | a request body to a `forebay_ir_request`: a string `content` or `system` becomes one text block flagged `$contentIsString` or `$systemIsString`, a member of the wrong type or a count outside 0 to 2^53 reads as absent, a stop sequence reads as JavaScript's `String` does, and every member nothing consumed is kept in `extensions`; a body that is no JSON this library can read (bad bytes, an empty body, a NUL in a string) or whose root is no object holds no request and answers the `FOREBAY_REPLY_INVALID_REQUEST` reply, status 400, with a message saying which; the client's headers answer as `forwarded_headers`, lower cased and less the 14 `NOT_FORWARDED` names (credentials a provider replaces, headers the transport sets, hop by hop headers), compared ignoring case |
| `encode_request` | an IR request to a body, the members in the order the translator builds them and keyed as `JSON.stringify` orders them; `$` keys in `extensions` are left out, except a tool's and a tool choice's, which are written whole; `thinking`'s members beside its type and budget (`display`, `block_binding`) are kept and written back; a request that names no maximum is given 32000, or 4096 past its thinking budget when that is more, since Anthropic requires one and every model it serves itself takes that many; one read from an Anthropic body without `max_tokens` is written without it |
| `decode_response` | a response body to a `forebay_ir_response`: a stop reason the translator knows is kept and any other, or none, is `error`, with the wire's own in `$stopReasonRaw` beside `$stopSequenceRaw`, `$typeRaw` and `$roleRaw`; usage counts read as the request's counts do; a JSON root that is no object is the empty response |
| `encode_response` | an IR response to a body, `id`, `type`, `role`, `content`, `model`, `stop_reason`, `stop_sequence`, `usage`, then the wire members of `extensions`; the raw extensions restore what was decoded and `$` keys never reach the body |

What a stream loses, since the IR has no event for it: a block of a kind the IR does not name (a server tool's call or
result) is opened as a text block without its members, a redacted thinking block loses its `data`, and
`citations_delta` and every other delta of another type yield nothing. A whole response keeps all of these.

A stream is read and written through a handle the caller opens and releases, one thread at a time:
`forebay_anthropic_stream_decoder` keeps the text of the frame not yet ended, so a piece may end anywhere, inside a
line, a frame or a CRLF. A feed that runs out of memory leaves its handle as it was, so the same piece may be fed again.

| operation | does |
| --- | --- |
| `stream_decoder_open`, `release_stream_decoder` | a new decoder, answered into the caller's empty handle (a NULL handle or one already set is refused MALFORMED); freeing one, NULL doing nothing |
| `stream_decode` | a piece of SSE text to the events of the frames it completed, as the translator's decoder reads them: a line ends at LF with one CR before it dropped, a frame at a blank line, its `data:` lines joined, a byte order mark before the first left out; comments, other fields, `ping`, frames of another type or of no JSON and deltas of another type yield nothing; a message delta keeps its stop sequence in `$stopSequenceRaw` |
| `stream_decode_finish` | a last piece, then the end: an unterminated last line and last frame yield as complete ones; a stream that by then had neither a `message_stop` nor an error frame ends in a message stop when it had given its stop reason, else in an error event, so one that was cut, is empty or is no event stream never reads as a complete answer; the decoder is left empty for a new stream |
| `stream_encoder_open`, `release_stream_encoder` | a new encoder, answered as a decoder is; freeing one |
| `stream_encode`, `stream_encode_finish` | IR events to SSE text, `event:`, `data:` and a blank line each, with the translator's defaults for what an event leaves out; an event of a kind the header does not name is refused MALFORMED |

Every body and lookup answer carries the reply it goes out in, so a proxy names no status, media type or header of
its own: `status` (0 where another decision names it, an error body's, or where the bytes are no reply, a request
body's), `content_type` and `headers`. A JSON body is `application/json`; a stream's every feed is a 200
`text/event-stream` reply with `cache-control: no-cache`; an encoded response and a listing are 200, and a lookup 200
or 404. An answer short of `header_count` gets the bytes alone.

**A line the host wrote for the user before an answer is no model's word**, so `decode_request` takes it off every request.
It is known by how it begins and ends (`src/told_line.h`), whatever the provider and the model in it are called, and a control
character in a name becomes a blank in it, as in a refusal. A block of an assistant that is on one line and begins and ends as one of
these lines is taken for it, so a model that quotes one as a block of its own is not heard.
**One conversation may go to the application's own service and to other providers.** That service refuses a thinking block it
did not sign, so with `shares_conversation` set a provider's signatures go out marked (`forebay:`) and its tool ids in letters
that service takes, `decode_request` takes both back and leaves out the thinking the service signed, and
`own_service_body` cuts the marked thinking out of the bytes on their way to the service. Thinking a provider did not sign goes out
with the mark alone and comes back to a provider with an empty signature. Thinking without a mark is not ours: it goes as it came,
since the service may be one whose models sign nothing. A block that broke off before it ended has no mark.
Of a signature that comes in several parts the first alone is marked, so an application has to join them. The cut scans the text
(`src/json_scan.c`) and copies all else unread; whatever it cannot read for sure it leaves whole. The cut is the same at every
request, so the service sees one unchanging conversation. `prompt_models` names the models of a batch.
`anthropic_shared_test` holds the bodies that only look as if something had to go.

Four operations write the proxy's own replies; the first three answer a `forebay_anthropic_body_answer`:

| operation | does |
| --- | --- |
| `error_envelope` | a reply kind and a message to `{"type":"error","error":{"type":...,"message":...}}`, the message escaped as JSON text and the type the kind's: `loader_proxy_error` for a proxy error, `api_error` for an API error and a provider failure, `invalid_request_error` for an invalid request, `rate_limit_error` for a rate limit |
| `model_listing` | the entries `routing.model_entries` answered, in order, to the `/v1/models` body: each entry as it is, `display_name` its name, `created_at` fixed, `max_input_tokens` and `max_tokens` its limits when it has them, in `data` with `first_id`, `last_id` and `has_more`; which models are listed, under which names and with which limits is routing's decision, never this one's |
| `model_lookup`, `release_model_lookup` | the same entries and a URL-decoded id to the first entry the id names (`found` 1, answer 200) or the `not_found_error` body (`found` 0, answer 404) |
| `rate_limit_reply`, `release_reply` | an upstream's own 429 (its headers, the latest reset, the clock's `now`, and the caller's zone name and its `offset_minutes` at the reset, since C does no zone lookup) to a `forebay_anthropic_reply_answer`: status 429, the upstream headers less `content-encoding`, `content-length` and the two `x-hub-` ones, the reset the latest of `reset_at` and the one `reset_time` reads from the upstream headers, `content-type`, `retry-after` (whole seconds to the reset, rounded up, else 60), and `anthropic-ratelimit-unified-status` and `-reset` when the upstream sent none, with the `rate_limit_error` body naming `h:mm AM` and the zone, or `try again later` for a reset not after `now` |
| `route_request`, `release_route` | a method and a path to what the proxy does with the request: `messages` for a POST to `/v1/messages`, `modelList` for a GET to `/v1/models` or `/v1/models/`, `modelLookup` with the id for a GET to `/v1/models/<id>`, `countTokens` for a POST to `/v1/messages/count_tokens`, `otherPrompt` for what else carries a prompt or may, else `passThrough`: batches, every request with a body, whatever its method, and every other write, to whatever path, since Claude Code sends a proxy no write but its messages and counts, and a query other than `beta=true` to a path that names a prompt, climbs or is escaped twice; the method is compared ignoring case, a query is cut off, and all but the model paths are read as an upstream may read them: escapes decoded, a backslash as a slash, empty and `.` segments left out. It lives here and not in `routing` because the paths are Anthropic wire names |

`estimate_tokens` answers a `/v1/messages/count_tokens` body from the request's text alone, for a caller that keeps the
prompt from the vendor whose tokenizer would count it. It comes out high on purpose, since a count that is too low lets a
context overflow: 58 and 769 for the two requests Anthropic's documentation counts as 14 and 403, and for a longer text
about 1.5 to 2 times the count, reckoned from its bytes and not from a tokenizer. A document counts a token
for each character of its base64, which for a scan is far too high, and one named by a URL or a file id only 4800.

`reset_time` is the one reading of when an upstream reply's limit resets, which `rate_limit_reply` uses and a
provider calls rather than reading the headers itself: a header value, trimmed, that is `+?[0-9]+(.[0-9]+)?` seconds
above zero; unless `anthropic-ratelimit-unified-status` says other than `rejected`, the latest of `anthropic-ratelimit-unified-5h-reset` and `anthropic-ratelimit-unified-reset` as epoch
seconds, else `now` plus `retry-after`, each times 1000 and truncated, the fraction read exactly in decimal; nothing
past 2^53 milliseconds. Its `forebay_anthropic_reset_answer` owns nothing and has no release.

`test/vectors/anthropic/` holds the translator's vectors, copied unchanged, and the `rate-limit-*`, `reset-time-*`, `decode-*`, `route-*`, `estimate-*`, `envelope-*` and `reply-*` ones of the operations the proxy needs beside them;
`anthropic_test` runs every `request-*` and `response-*` one in both directions through the definition, each `rate-limit-*`
one through `rate_limit_reply`, each `reset-time-*` one through `reset_time`, each `decode-*` one through `decode_request` with its headers, each `route-*` one through `route_request`, each `estimate-*` one through `estimate_tokens`, each `envelope-*` one through `error_envelope`, each `reply-*` one through its direction with the reply its answer names, `anthropic_stream_test` every `stream-*` one, a decode
also split in two at every byte and fed a byte at a time, and `anthropic_out_of_memory_test` fails each allocation of
every vector, singly and from that one on.
## The openai service

`openai` translates the OpenAI chat completions bodies and SSE stream to and from the same IR, the port of
`openai-translator` with the defects ruled in spisor rev 332 fixed; nothing of HTTP, URLs or keys. Its operations are
`anthropic`'s first ten: decode and encode a request and a response, and the stream decoder and encoder. A reasoning
model's `reasoning_content` is thinking both ways, an error frame is an error event and back, tool calls are numbered
per call, usage carries the cached and reasoning counts with the input less the cached tokens (the IR's input counts no
cache read) and every other count in the usage's `extensions`, and a stream that ends without `[DONE]` ends its message
after a finish reason or reports the truncation. The finish reasons, the usage counts and the data URL split are each
decided once, in `stop_reason_map`, `usage_map` and `data_url`, which `anthropic` shares where it reads the same thing.

A request of another format names its maximum as `max_completion_tokens`, since OpenAI deprecated `max_tokens` and its
reasoning models reject it, and a stream asks for its usage with `stream_options`. **A compatible server that knows only
the older members** may refuse either or ignore the maximum. Both names cannot be sent, since OpenAI refuses the old one,
and a body cannot know its server, so the caller says it: `$openai.maxTokensField` as `max_tokens` and
`$openai.streamOptionsIsAbsent` as true in the request's `extensions` write the older body, the notes an OpenAI body that
was written so reads as.

`test/vectors/openai/` holds every case of the translator's JUnit and TypeScript suites as a vector, and one or more for
each fix; a vector the service refuses says `refused` in place of an `output`. `openai_test` runs each through the
definition, a stream decode also split in two at every byte and fed a byte at a time, and `openai_out_of_memory_test`
fails each allocation of every vector, singly and from that one on.

## The responses service

`responses` asks a server that speaks OpenAI's Responses format, which OpenAI's models from GPT-5.4 on need for tools and
thinking together: it writes the request and reads the answer, whole or streamed. It does not serve an application that
speaks the format itself.

- **The system prompt is the first item of `input`, a `developer` message**, not `instructions`: from GPT-6.2 on the vendor
  puts those behind the input and bills them uncached every time. Nothing before the newest turn is ever rewritten, since a
  change there costs the cache and the thinking after it.
- **Nothing is stored by the vendor** (`store` false), so its encrypted `reasoning` items have to come back unchanged. Each
  travels to the application in the `signature` of a thinking block, `$responses:{"origin":...,"item":...}`, and is taken
  out again for a request to the same `origin`, the caller's word for who can read it. Sealed thinking the vendor refused
  all the same is named by the caller as `refused`, with the mark `encode_request` answered for it, and stays out with
  all before it, so no later turn is refused for it again. A message beside it goes without the id it had. A message's `phase`, which the vendor
  asks for back too, travels in an empty thinking block before the message.
- **A tool call the answer was cut off in can never be taken for a whole one.** A whole answer leaves it out. In a
  stream, where its beginning is told already, its arguments end in a `{` that makes them no JSON. It is not held back
  until it is whole, since Claude Code gives a stream up after five minutes without a byte.
- **A model that may think is not sent `temperature` and `top_p`**, which it refuses, unless the caller knows better.
- **Content the format has no part for is a text saying so**, since a model shown an empty tool result takes it for one.
- **Tools are sent with `strict` false.** Left out, the vendor would rewrite a schema until it fits its strict mode.

`test/vectors/responses/` is written from OpenAI's reference as of 2026-12-24; `responses_test` and
`responses_out_of_memory_test` run it as `openai`'s are run.

## Effort, and what a format has no place for

`effort` of a request is one word in all formats: Anthropic's `output_config.effort`, `reasoning_effort` of `openai`,
`reasoning.effort` of `responses`, and Gemini's `thinkingLevel`, which takes the place of a thinking budget. An encoder
writes the word it is given: which words a model takes is the caller's to know. Anthropic's effort can change inside a
conversation, by a system turn; `decode_request` reads the one the last turn runs at. `output_schema`, the JSON Schema an
answer must follow, is written by `anthropic` and `responses`.

No encoder leaves anything out without saying so: `encode_request` of every format answers `left_out`, the names of what
the request held and the format has no place for, which `left_out_test` checks. Cache marks are the exception, since the
other vendors cache by themselves.

## The gemini service

`gemini` translates the Gemini `generateContent` bodies and `streamGenerateContent` SSE stream to and from the same IR,
the port of `gemini-translator` with its defects fixed as `openai`'s were; nothing of HTTP, URLs, keys or a provider's
envelope. Its operations are `openai`'s. A function response is named as its body named it, a member a body left out is
left out again, and a part's, a candidate's and a usage's members the IR does not read are kept for writing back. In a
stream an image or a part of no stream shape arrives as a whole block, an error frame is an error event and back, a part
after the finish reason or a stream that ends before one is an error event, and the usage of every frame is merged. It
shares `stop_reason_map`, `usage_map`, `body_read` and `event_feed` with `openai`.

A tool's schema is JSON Schema in the IR and goes into `parametersJsonSchema`, the member Google's `FunctionDeclaration`
takes JSON Schema in; `parameters` takes Google's own `Schema`, which has no `$schema` and no `additionalProperties`, and
is written only for a schema a Gemini body held there. A written body never names the model: Google's REST path does.

`test/vectors/gemini/` holds every case of the translator's JUnit and TypeScript suites as a vector, and one or more for
each fix; `gemini_test` and `gemini_out_of_memory_test` run them as `openai`'s do.

The test-only IR JSON codec the vectors are read with has its own `ir_codec_test` round trip and
`ir_codec_out_of_memory_test`.

## The pages service

`forebay.pages.0` draws the pages every program with providers shows in its terminal: the providers, one of them, all accounts, what
can be added, and picking a model. It is `hostOnly`: the program that owns the terminal gets it, no plugin does. Its id ends
in `.0`, so it may still break. `include/forebay/pages.h` names the pages and what `open` takes. Unlike the other services it
keeps state, reads the clock and starts threads.

It knows no connector. Which are on comes from `ui.session`, and everything else from each connector's own declared
actions through `processes.run_action`, in the shapes `spisor/library`'s CONTENT.md gives under "What an action says of itself":

- **Its listing** gives the services, how each stands and the models. A page is told at once, a connector that has not answered
  says `asking`, and what it listed before stays meanwhile. It is asked by one run at a time, and
  what is wanted meanwhile is asked once more after that one answered. After 10 seconds the page says that it does not
  answer; `r` then has that run stopped and the connector asked again once it ended. One that ignores being stopped is waited
  for, never run twice at once. When the plugins cannot be read, those known before are asked again all the same.
- **An item's state** is said in the plugin's own words, so no page claims that a login works. A limit is shown as the user's clock
  has its end, and as unknown when the connector names none.
- **What a narrow window may cut** is said beneath the page as well, while the cursor is on the row: how it stands when that is
  long, and when picking a model always, with the service. A list names a limit in short, `until 13:30` or `until Sun 09:05`.
- **An action** runs from one page: its question, its form, what its connector asks back, and what it would change of what the
  plugin may reach, each question standing on No. Leaving the page stops it. What came of it then, stopped, failed, refused or
  done all the same, is said beneath the page seen next, in the words of `run_action`, which name what it could not take back and that something it started may
  still run. What a listing says beside its items, or when it was stopped to be asked again, is said there too, by its plugin's name.
- **What no page said before the pages were closed** is said by the next ones of that host only as far as these pages know it
  themselves: which action of which plugin, how it ended and when, that its words were not shown, and to look whether something
  it started still runs, and into the plugin's settings if one was to be changed for it. That is kept in `<state>/hosts/<host id>/forebay/untold.json`, among the host's own files,
  so it goes when the host is removed, and nothing is written for a host that is not registered. On POSIX only the user may read
  it. An entry leaves the file once a page was drawn with it: a program that dies before, and a file that cannot be written, have it
  told again. One that cannot be written when the pages are closed is lost. A file of more than 8 KB, or one a newer version wrote, is left
  alone and unread, and what these pages would keep is lost while it is there. The oldest entries go before a file of ours grows so
  large. A listing that closing the pages stops is not kept.
- **A plugin that is off or not installed** leads to the program's own page for it.
- **The size of a model** is `context` in a listing's model, optional: how many tokens it takes at once, a number of 1 or more; any
  other is taken for not said. It is documented here and not with the rest of the listing, since only a connector's models have one.
- **Whether a key is there** is an item's `credential`, shown as `saved`, `signed in`, `none` or `missing`. A plugin's own word is
  never shown in its place, so one that puts a key there by mistake does not show it. Beneath a list it is
  said in a sentence only where the plugin has none of its own for how the item stands, or the same would be said twice; that one is
  missing is said always, unless those words are a problem's. The page of
  one item or account says it always, as `Key: saved`; that of an item with accounts leaves it to them.
- **Why an item is paused**, its `said`, stands on its own page; a list says `paused` alone.
- **Every account has a row** of its own: those in an item's `accounts`, else the item. An item's page leads to its accounts alone, and
  an account to its own page: how it stands and what can be done at its item. **An action begun there is not told the account**, since
  an action declares an input for its item and none for an account; the page says so. A connector that sends none of the three has its
  pages as they are without them.
- **A list of accounts ends at 500** and says above its rows how many there are, since its search does not find the others either.
- **What a listing has under `problems`**, texts, stands above the providers, each behind its connector's name.
- **An id in a page's name that others follow** is written with `%2F` for a slash and `%25` for a percent sign, so that item `a` with
  account `b/c` and item `a/b` with account `c` are two pages.

**A picked model is told by its full id**, `<provider>:<model>`, its name, and how a slot of the model map names it. The full id is given
also while one provider alone offers the model, so what an application keeps means the same when another comes or its own leaves.
The pages show the name and the service, never that id.

**A program asks `offers` what is on offer**, and is told by the chooser's `changed` when that is new, so it asks no connector
itself. Before anything is known `offers` begins the reading the pages share. A connector that has not said stands in it by its own id, since the name its models go by comes
with its answer: a chosen model that is missing is gone only once all have said. A listing whose `provider` holds `:` or `/` counts as a
failed answer, since no id could name its models.

**Secrets.** What is typed as one is handed to `run_action` alone, is told back to the terminal only as held, is taken out of whatever
that action answers or fails with where it stands as it was typed, with or without the spaces around it, whatever its length, and
is overwritten when the action ended and the page is left. One said shortened, in another case, broken over lines or encoded is not
recognised, nor one the plugin made itself, so these pages never write a text of a plugin or of `run_action` to disk. What a connector says
in a later listing is its own.

`src/pages/sheet.h` is what a page is written to before the terminal is told, so no lock is held while another library is
called. `pages_test` walks the pages on one thread with a stand-in terminal and services, `pages_offers_test` asks what is on offer, `pages_threads_test` with real threads,
`pages_untold_test` closes and opens them again,
and `pages_out_of_memory_test` fails each allocation in turn, those of the slow work too.

## Building and testing

```
cmake -S . -B build
cmake --build build --config Debug
ctest --test-dir build --output-on-failure -C Debug
```

The shared C conventions come from `spisor/library`, built from the checkout under `siblings/library`
at the commit `repo.json` declares (CI checks it out; locally a link to the checkout does), and so do
weivel's `core`, `standard` and `c` under `siblings/`. The tests call the definitions through the built shared
library, one CTest executable per concern; `declaration_test` reads `library.json` and the text of the contracts with the
weivel standard, requiring a service for every getter and a contract for every header that includes `definition.h` without
one, and `weivel_host_load_test` loads the library through `weivel/c`'s host, which holds the declaration and every
definition to the text. The build writes that text with the standard's `weivel-describe` from `spisor/status.h` and every
`include/forebay` header, so a language that cannot read a C header binds the definitions from it, and stops when the
finished library differs from its declaration or its text. The text is not committed; `forebay_library_offsets` compares every offset the compiler chose with the text's. `forebay_library`
links `weivel_standard` statically, and no other weivel library, and exports its definitions and its text and nothing
else, which `forebay_exports_only_definitions_test` holds.
`forebay_library_short_shape_test` and `forebay_library_empty_answer_test`, added by `spisor/library`'s
`spisor_add_described_checks`, walk those descriptions through the built library: every operation with each
size-prefixed argument and answer one byte short of its first shape, and every operation whose answer counts an array, text or
bytes with that count nonzero beside NULL storage, each refused MALFORMED with every answer untouched. They walk the
services alone: a contract has no definition here to call, so the
offsets and the `layouts` check are what hold it. The `layouts`
program prints every public
struct's fields with offset, size and `sizeof`, held to the headers by `spisor/library`'s
`cmake/layouts_check.cmake`, and a translation of a header in another language is checked against it. The shared
library links `spisor_allocator`, the tests may take `spisor_allocator_counting`, and every out-of-memory test
requires an empty answer. CI runs six jobs: Debug under ASan and UBSan on Linux and macOS, Release on all three,
and Debug on Windows.

### Bound from TypeScript

`test/bindings/` proves that a language which cannot read a C header binds forebay-library from its text alone, through
weivel's generic binding: no file translates a forebay header, and the tests name `forebay_step_answer.walk` and
`forebay_walk` only as strings, the data a check is about. `bindings_typescript` loads the built `forebay_library` from
`library.json` through weivel/typescript's host, given the standard as its reader: `routing`'s `step` answers a request for
a slot's model as a call of the chain's first entry with the `forebay_walk` handle its report hands back, and a second
`step` taking that walk and a report that the entry threw answers a call of the next entry with a warning logged, every
answer read as plain values; a copy of `routing`'s description with `forebay_step_answer.walk` moved by 8 bytes is refused
naming the member, and the same copy unmoved binds. `bindings_typescript_cost` prints a `spisor-bindings-measurement` line,
the median time of a `routing.arrival` beside the binding's own echo benchmark, which nothing judges. A binding test in Java
comes back once weivel/java reads the text a library carries (weivel S-47).

weivel/typescript comes from `siblings/typescript` at the commit `repo.json` pins, or from `SPISOR_WEIVEL_TYPESCRIPT_DIR`,
and is built into the build tree, never into the checkout: its dependencies installed with `npm ci` and its sources
compiled beside them. The tests need the node weivel/typescript's `engines` names and npm on the `PATH`. Without them,
without a checkout, on a sanitized build or on a 32-bit platform each test is registered as skipped, saying why. Nothing
under `test/bindings/` is linked into, staged beside or installed with any shipped artifact: the standard's `echo` the cost
test measures against is built into `test/bindings/echo`, apart from the shipped library.

`contracts/ir.schema.json` keeps the IR's schema as a file, which `include/forebay/ir.h` follows member for member,
with its documents in `test/vectors/ir/`; nothing here validates against it.

## Releasing

A `v*` tag runs `intisy/workflows`' `library.yml`, which builds `forebay_library-linux-x64.so` and
`forebay_library-win32-x64.dll`, and publishes them with `library.json` and `SHA256SUMS` as a GitHub release.
Publishing is halted, and that workflow cannot release the 0.8.0 declaration yet: it reads a top-level
`binary` the weivel standard's format does not have (spisor S-92). The releases below are the JSON builds.

### Released

| version | commit | asset | SHA-256 |
| --- | --- | --- | --- |
| `v0.1.0` | `f870fd9934e4664b1ab61151d6a91b1f9afc23d1` | `apps-linux-x64.so` | `c9fadf1be92669abff11b81a0ac3cf1d1a620b51a785be383a4836d62f9cba16` |
| | | `apps-win32-x64.dll` | `ab82e9fcce22f5c1e032c924f5deafdbd14421ab2c60026fc7f20165f8f7c59a` |
| | | `library.json` | `8bc33a51b755b8cb1dd167279fd2a53605c5de909d0150af1982f90177dd8b86` |
| `v0.1.1` | `d53d49faef12597ff5075ccd8549a6258185506a` | `apps-linux-x64.so` | `511a24739c7f05ff3c58d32171c42b3ee3c5bf840afad074aeaeba7d4d77f2cd` |
| | | `apps-win32-x64.dll` | `ecc2616750b6f1168c127ddf3619b9d46e06c4e47078155681558e565e5c5f0d` |
| | | `library.json` | `420e0f66f8b82b5ec4704c87089ec79caf9475e68262bd1b5878e079faefa2f6` |
| `v0.1.2` | `12aed9a645ced7c3ea010ca1fbe8f5df62fe32fd` | `apps-linux-x64.so` | `ca9b8138b25db256f28324549b677fa920e700b09d948728a8ed94bb1bc868d5` |
| | | `apps-win32-x64.dll` | `f2d5554b3f232271bbb5ade94d4af5bd4f320748484a3cf9915b3c4975d974c9` |
| | | `library.json` | `7f08130d8b600a6e77260e5817c1338dc8707bcbec9003753b790806b7430264` |

`v0.1.1` takes the JSON grammar, the UTF-8 decoding and JavaScript's string rules from `spisor/library`
(`89a5e96`) instead of carrying its own copies, raises out of memory where `v0.1.0` answered an empty
registry, and declares version `0.1.1`. The answers are otherwise those of `v0.1.0`.

`v0.1.2` matches environment names ignoring ASCII case on Windows, as `process.env` does there, so
a native variable spelled in another case is found, taking that from `spisor/library` (`c8fb644`),
and declares version `0.1.2`.

A consumer pins the latest digests: <https://github.com/forebay/forebay-library/releases/tag/v0.1.2>.
