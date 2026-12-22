# Epic achievements fixtures

Written by hand in the shape of Epic's replies, as Legendary's `achievements` command and
Epic's launcher store GraphQL endpoint return them. The sandbox, product and account IDs,
the tokens and every name below are made up; nothing here came from a real account.

- `token.json`, `token-refreshed.json`: the account service's reply to an authorization
  code and to a refresh token.
- `token-invalid-grant.json`: its reply to a code or refresh token it no longer accepts.
- `definitions.json`: a game's achievements, one with an image on a host Omakade refuses.
- `definitions-none.json`, `definitions-null.json`: a game Epic lists with no achievements,
  and one Epic has no achievement record for.
- `player.json`: the player's unlocks and progress for `definitions.json`.
- `player-none.json`: a player with no record for the game.
- `player-unauthorized.json`: a GraphQL error carrying a 401, the shape Omakade treats as a
  refused access token.
