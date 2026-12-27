# Keys for the upgrades of the wall panel

*For the maintainers who release the panel system.*

A panel accepts an upgrade only if it has a signature from one of the public keys in this folder. There are two:

- `release.pub`: the release job uses its private key, which is the repository secret `PANEL_SIGNING_KEY`.
- `spare.pub`: its private key stays offline. Use it if the first key is lost or if a different person gets it. Without a spare key, all users must then write their cards again.

Without the two files or the secret, the release job does not make a card image.

To make new keys, run this on your own computer, not in CI:

```bash
umask 077
for name in release spare; do
  openssl genpkey -algorithm ed25519 -out "$name.pem"
  openssl pkey -in "$name.pem" -pubout -out "$name.pub"
done
gh secret set PANEL_SIGNING_KEY --repo iainchesworthlabs/aqualink-automate < release.pem
```

Put `release.pub` and `spare.pub` into this folder. Keep the two `.pem` files offline in two places. Never put a `.pem` file into the repository.
