<div align="center">

<img src="src/logo.png" width="96" alt="Logo ZerkoCleaner">

# ZerkoCleaner

**Supprime tes propres messages Discord. Rapide, propre, un seul petit .exe.**

![Windows](https://img.shields.io/badge/Windows-10%20%7C%2011-4C8DFF?style=flat-square)
![C++](https://img.shields.io/badge/C%2B%2B17-natif-3DD68C?style=flat-square)
![Taille](https://img.shields.io/badge/taille-~700%20Ko-F5B544?style=flat-square)
![Licence](https://img.shields.io/badge/licence-MIT-A9A9B2?style=flat-square)

[English](README.md) · **Français**

<img src="docs/demo.gif" width="860" alt="Démo ZerkoCleaner">

### [⬇ Télécharger la dernière version](../../releases/latest)

</div>

---

## Pourquoi

Discord n'a pas de bouton « supprimer tous mes messages ». ZerkoCleaner le fait pour toi, sur un salon ou **tous tes MP d'un coup**, avec une vraie interface fluide au lieu d'un script qui fait peur.

## Fonctions

- 🧹 **Un salon ou tous tes MP** en une seule fois
- 💾 **Sauvegarde avant suppression** : chaque message est d'abord écrit dans un fichier texte
- 🧪 **Mode simulation** : tu vois ce qui partirait, rien n'est touché
- 🔎 **Filtres** : seulement les messages qui contiennent un mot, ou entre deux dates
- 🐢 **Limites Discord gérées toutes seules** : ça ralentit quand Discord le demande, jamais bloqué
- ⏸ **Pause, reprise, arrêt** à tout moment
- 🌍 **Français et anglais**, en un clic
- 📊 **Progression en direct, temps restant, journal et rapport exportables**
- 🪶 **Un seul .exe d'environ 700 Ko** : C++ natif / Direct2D, rien à installer

## Captures

| En cours | Tous mes MP |
|---|---|
| ![En cours](docs/run_fr.png) | ![Tous mes MP](docs/dms_fr.png) |

## Utilisation

1. Télécharge `ZerkoCleaner.exe` dans [Releases](../../releases/latest) et lance-le.
2. Colle ton **token Discord** (voir plus bas).
3. Choisis **Un salon** (colle le lien ou l'ID du salon) ou **Tous mes MP**.
4. Laisse **Simulation** activée pour un premier essai, puis coupe-la pour vraiment supprimer.
5. Clique sur **Lancer la simulation**, ou **Supprimer mes messages** quand la simulation est coupée.

Les sauvegardes vont dans `Documents\ZerkoCleaner\`.

<details>
<summary><b>Trouver l'ID d'un salon</b></summary>

Discord → Paramètres → Avancés → active le **Mode développeur**.
Puis clic droit sur un salon ou un MP → **Copier l'identifiant du salon**.
</details>

<details>
<summary><b>Trouver ton token</b></summary>

Ouvre Discord dans ton navigateur, appuie sur `F12`, onglet **Réseau**, clique sur un salon, choisis une requête vers `discord.com/api` et copie l'en-tête `authorization`.

> ⚠️ Ton token, c'est la clé de ton compte. **Ne le donne jamais à personne.**
</details>

## Sécurité

- Ton token n'est **jamais enregistré** et n'est envoyé qu'à `discord.com`.
- L'outil supprime **uniquement tes propres** messages.
- Aucune télémétrie. Tout le code source est ici.

Windows SmartScreen peut avertir au premier lancement (exe non signé) : **Informations complémentaires → Exécuter quand même**, ou compile-le toi-même.

## Compiler

Il faut **Visual Studio 2022** avec *Développement Desktop en C++*, puis lancer `build.bat`.

## Avertissement

Automatiser un compte utilisateur (« self-bot ») est contraire aux conditions de Discord et peut entraîner un bannissement. À tes risques. Projet non affilié à Discord Inc.

## Licence

[MIT](LICENSE)
