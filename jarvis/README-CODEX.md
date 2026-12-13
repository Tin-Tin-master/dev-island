> Historical standalone setup notes from the supplied Jarvis archive. For the current Island text, microphone and Telegram integration, read [README-ISLAND.md](README-ISLAND.md).

# Jarvis + Codex (NixOS)

Այս թարմացումը քո Python/aiogram Telegram bot-ին ավելացնում է տեղական
Codex CLI։ Ձայնային մուտք այս տարբերակը չի ավելացնում. հրամանները ուղարկվում են
Telegram-ում տեքստով։ OpenRouter/Ollama զրույցը շարունակում է մնալ լռելյայն ռեժիմը։

## Տեղադրում

1. Թարմացման ZIP-ից ֆայլերը պատճենիր գործող `~/JarvisYnger` պանակի մեջ։
   Նախ պահիր հին `bot.py`-ի պատճենը։ ZIP-ը չի պարունակում քո `.env`-ը,
   հիշողության բազան, լուսանկարները կամ `.venv`-ը։ Դրանք պահիր գործող նախագծում։
2. `codex.env.example`-ի կարգավորումները ավելացրու գործող `.env`-ի վերջում։
   Յուրաքանչյուր բանալին պետք է լինի մեկ անգամ։ Պահպանիր գործող `BOT_TOKEN` և
   `ALLOWED_USER_ID` արժեքները։
3. Այս նախագծի համար օգտագործվող Codex-ի տարբերակը ստուգիր և մուտք գործիր
   նույն Linux օգտատիրոջով, որով աշխատում է bot-ը։ Քո Zsh alias-ի օրինակով՝

   ```zsh
   codex --version
   codex login status
   # Անհրաժեշտության դեպքում՝ codex login
   ```

   `CODEX_COMMAND`-ի Nix հրամանն ուղղակիորեն գործարկում է unstable-ի Codex-ը։
   Bot-ը չի բեռնում `.zshrc`-ը։ Եթե հետագայում Codex-ը տեղադրես համակարգային կամ
   user profile-ում, `CODEX_COMMAND`-ում նշիր իրական executable-ը։

4. Քո գործող միջավայրում գործարկիր՝

   ```zsh
   cd ~/JarvisYnger
   nix-shell
   # Միայն եթե գործող .venv-ում կախվածություններն արդեն չկան՝
   python -m pip install -r requirements.txt
   bash start-jarvis.sh
   ```

   Գործող bot-ի երկրորդ պատճեն մի գործարկիր։ Եթե այն արդեն systemd-ով է աշխատում,
   ֆայլերը փոխելուց հետո վերագործարկիր հենց այդ սերվիսը։ Այն պետք է աշխատի
   նույն `tigran` օգտատիրոջով, ունենա Nix-ը և `bwrap`-ը PATH-ում, և օգտագործի
   քո Python միջավայրը։ Գործող unit-ի `/usr/bin/env python3 ...` տողի փոխարեն
   կարելի է դնել՝

   ```ini
   ExecStart=/run/current-system/sw/bin/bash /home/tigran/JarvisYnger/start-jarvis.sh
   Environment=PATH=/home/tigran/.nix-profile/bin:/etc/profiles/per-user/tigran/bin:/run/current-system/sw/bin:/run/wrappers/bin
   ```

   Unit-ը փոխելուց հետո անհրաժեշտ է `daemon-reload` և սերվիսի restart։ Եթե
   unit-ը NixOS-ի կարգավորումով է ստեղծվում, փոփոխիր այդ կարգավորումը և rebuild արա։

## Օգտագործում Telegram-ում

Միայն `ALLOWED_USER_ID`-ով սեփականատիրոջ անձնական chat-ում՝

```text
/project /home/tigran/projects/my-cpp-project
/codex Ուսումնասիրիր նախագիծը և բացատրիր կառուցվածքը։ Ֆայլերը մի փոխիր։
/codex Ուղղիր main.cpp-ի սխալը և աշխատեցրու թեստերը։
```

Հաջորդ `/codex` հաղորդագրությունը շարունակում է հենց այդ Telegram chat-ի
Codex session-ը։ Նախագիծը փոխելիս սկսվում է նոր session։

```text
/ai codex
Ուղղիր նախորդ փոփոխության compilation error-ը
```

`/ai codex` ռեժիմում սեփականատիրոջ բոլոր սովորական տեքստերը գնում են Codex-ին։
Դրանք այլևս չեն ընկնում հին `status`/`shutdown` բառերի ավտոմատ ստուգման մեջ։
Գործող բացահայտ slash հրամանները, օրինակ `/status`, հասանելի են մնում։

```text
/ai auto
```

Վերադարձնում է քո նախկին OpenRouter → Ollama ռեժիմը և դրա սովորական
`jarvis` անվան/session-ի կանոնները։ `/codex`-ը աշխատում է երկու ռեժիմներում էլ։

Այլ հրամաններ՝

- `/project` — տեսնել ընթացիկ նախագիծը։
- `/codex` — օգնություն, sandbox և ռեժիմի տվյալներ։
- `/codex_reset` — մոռանալ ընթացիկ Codex session-ի կապը, հաջորդ հարցումով սկսել նորը։
  Սա չի ջնջում Codex-ի ֆայլերը և չի հետարկում կոդի փոփոխությունները։
- `/codex_cancel` — կանգնեցնել ընթացիկ Codex գործընթացն ու դրա subprocess-ները։
  Արդեն կատարված ֆայլային փոփոխությունները կարող են մնալ։
- Հին `/clear`-ը մաքրում է միայն նախկին SQLite chat history-ն, ոչ Codex-ի session-ը։

## Ինչպես է աշխատում

Օգտագործվում է պաշտոնական `codex exec --json` և հաջորդ հարցումների համար՝
`codex exec resume SESSION_ID`։ Հաղորդագրությունը փոխանցվում է stdin-ով։
Shell չի գործարկվում հարցումը վերլուծելու համար։ Առանձին OpenAI API key պետք չէ,
եթե տեղական CLI-ն արդեն մուտք է գործել քո թույլատրված ChatGPT account-ով։
Account-ի և workspace-ի սահմանափակումները շարունակում են գործել։

Լռելյայն `workspace-write` sandbox-ն է։ Codex-ը կարող է գրել ընտրված նախագծում
և sandbox-ի թույլատրած ժամանակավոր պանակներում։ Սա read access-ի ամբողջական
մեկուսացում չէ։ Մարդուց հաստատում պահանջող կամ sandbox-ից դուրս գործողությունները
չեն ստանում bot-ից approval. CLI-ն գործարկվում է `approval_policy="never"`-ով։
Փոփոխությունները ստուգիր `git diff`-ով։ Read-only աշխատանքի համար `.env`-ում դիր
`CODEX_SANDBOX=read-only` և վերագործարկիր bot-ը։

Telegram chat-ի ընտրված նախագիծը, AI ռեժիմը և session ID-ն պահվում են
`codex_state.sqlite3`-ում, այնպես որ bot-ի restart-ից հետո կապը պահպանվում է։
Codex-ի զրույցները մնում են դրա տեղական store-ում (`~/.codex`)։ Bot-ի նախկին
հիշողության բազան չի փոխվում և ավտոմատ չի ուղարկվում Codex-ին։

Միաժամանակ գործարկվում է մեկ Codex առաջադրանք։ Timeout-ը լռելյայն 900 վայրկյան է,
փոխվում է `CODEX_TIMEOUT`-ով։ Երկար պատասխանները ստանում ես որպես TXT փաստաթուղթ։
Տեխնիկական MCP progress/log ելքը չի ուղարկվում Telegram chat։

## Ստուգում և սահմանափակումներ

```zsh
python -m unittest discover -s tests -v
```

Թեստերը օգտագործում են կեղծ տեղական CLI և Telegram message-ներ՝ առանց Telegram-ին,
OpenAI-ին կամ այլ ծառայության հարցում ուղարկելու։ Ստուգվում են stdin/argv փոխանցումը,
session-ի շարունակումը և restart-ը, sandbox կարգավորումները, timeout/cancel-ը,
սեփականատիրոջ ստուգումը և Telegram պատասխանի ուղարկումը։

Իրական Telegram polling-ը և քո համակարգչում Codex-ի build/edit աշխատանքը այս
միջավայրից չեն գործարկվել։ Առաջին փորձը արա առանձին Git նախագծի վրա։

Պաշտոնական փաստաթղթեր՝

- https://learn.chatgpt.com/docs/non-interactive-mode
- https://learn.chatgpt.com/docs/developer-commands

Քո տրամադրած սկզբնական արխիվում `.env`-ով բանալիներ կան։ Այս ZIP-ում դրանց
արժեքները ներառված չեն։ Եթե դրանք գործող բանալիներ են, թարմացրու bot token-ը
և համապատասխան API key-երը, ապա նոր արժեքները պահիր միայն քո տեղական `.env`-ում։
