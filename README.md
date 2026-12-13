<h1 align="center"><img src="preview/dev-island-banner.svg" width="100%" alt="Dev Island — KDE Plasma 6 և NixOS"></h1>

<p align="center"><strong>Երաժշտությունդ, հավելվածներդ ու տերմինալդ՝ Plasma-ի պանելում։</strong><br>
Սեղմիր փոքրիկ Island-ը՝ աշխատանքային տարածքդ բացելու համար։</p>

<p align="center">
  <a href="#install">Տեղադրում</a> &nbsp;·&nbsp;
  <a href="#tour">Շրջայց</a> &nbsp;·&nbsp;
  <a href="#appearance">Տեսքեր</a> &nbsp;·&nbsp;
  <a href="https://github.com/Tin-Tin-master/dev-island/releases/tag/v0.35.0">Թողարկում 0.35.0 ↗</a>
</p>

<a id="install"></a>

## Տեղադրում մեկ հրամանով

**NixOS · KDE Plasma 6 · ինտերնետ կապ**

Բացիր **Konsole**-ը և գործարկիր՝

```bash
nix --extra-experimental-features 'nix-command flakes' profile install --option cores 4 \
  'https://github.com/Tin-Tin-master/dev-island/releases/download/v0.35.0/dev-island-0.35.0-install.tar.gz#default'
```

Հավելվածների ցանկից բացիր **Dev Island** կամ մուտքագրիր `dev-island --show`։

<details>
<summary>Տեղադրում արդեն ներբեռնած արխիվից</summary>

Պահիր [տեղադրման ֆայլը](https://github.com/Tin-Tin-master/dev-island/releases/download/v0.35.0/dev-island-0.35.0-install.tar.gz) `~/Downloads` պանակում և գործարկիր՝

```bash
nix --extra-experimental-features 'nix-command flakes' profile install --option cores 4 \
  "tarball+file://$HOME/Downloads/dev-island-0.35.0-install.tar.gz#default"
```

</details>

<a id="tour"></a>

## Շրջայց Island-ում

[![Dev Island-ի Main էջը՝ ձախում համակարգի ցուցիչները, աջում հավելվածներն ու դյուրանցումները](preview/main-menu.png)](preview/main-menu.png)

*Main էջը փորձնական տվյալներով։ Սեղմիր նկարը՝ մեծացնելու համար։*

| Ուզում ես… | Բացիր |
| :--- | :--- |
| Նայել օրացույցը, օգտվել փոխանակման բուֆերից կամ գտնել հաճախ օգտագործվող դյուրանցումը | **Main** |
| Telegram-ն ու Notion-ը պահել կողք կողքի կամ ավելացնել քո հավելվածը | **+ → Add installed application…** |
| Կառավարել նվագարկումը կամ հրաման գործարկել Island-ից | **Music** կամ **Terminal** |
| Ձայնով խնդրել «Открывай Telegram» կամ զրուցել քո հաշվին միացված Hermes-ի հետ | **Jarvis**․ խոսքի ճանաչումն ու ձայնային ընթերցումը կարող են աշխատել տեղում։ |

<a id="appearance"></a>

## Պանելում կամ առանձին պատուհանով

**Panel** ռեժիմում Island-ը բացվում է հենց Plasma-ի պանելում։ **Floating** ռեժիմն ընտրիր, երբ ուզում ես այն պահել առանձին պատուհանում։

| Դյուրանցումներ՝ երեք սյունակով | Coucou՝ երկու սյունակով քարտեր |
| :---: | :---: |
| [![Դյուրանցումների երեք հավասար սյունակ](preview/equal-shortcuts.png)](preview/equal-shortcuts.png) | [![Դյուրանցումների քարտերը Coucou տեսքով](preview/coucou.png)](preview/coucou.png) |

---

[MIT լիցենզիա](LICENSE) · [Երրորդ կողմերի բաղադրիչներ և լիցենզիաներ](third_party/) · [Հայերեն տեղադրման ուղեցույց](https://github.com/Tin-Tin-master/dev-island/releases/download/v0.35.0/Dev-Island-0.35.0-Install-HY.txt)
