# Security notice: 1.2.0, 1.2.1 and 1.2.2-beta.1

**Do not install these releases on more miners.** No corrected release is available yet.

**Affected versions:** 1.2.0, 1.2.1 and 1.2.2-beta.1. This was confirmed by inspecting the published files.

**Impact:** anyone who can reach the miner over the network may be able to take full control of it, including its settings and pool login.

- **Diagnostic page without a login.** A diagnostic function in the web interface does not check who is using it, and it can be misused to gain full control.
- **Default accounts.** Several accounts with full rights have a default password, and SSH accepts it. There is also an extra vendor account with full rights.
- **Developer key.** A developer's SSH public key is installed for the `root` account. In an offline test, the SSH server in these releases refused this type of key, so it probably cannot be used to log in. It still should not be there. Its fingerprint is `SHA256:8gEOGD+evSCYv7inQWRYyCztTX9waRh6nk2oEkSdfU8`.
- **Separate logins.** The dashboard and SSH have separate passwords.

**Changing the dashboard password is not enough.** It does not change the SSH passwords, remove the developer key or protect the diagnostic page.

**What to do now**

1. Do not put the miner on the internet. Remove any port forwarding to it, and block incoming IPv6 connections.
2. Move it to a separate network or VLAN that only computers you trust can reach. Do not use guest or shared Wi-Fi for this.
3. Let it make only the outgoing connections it needs, such as to your mining pool.
4. If you cannot isolate it, switch it off until a corrected release is available.
5. If untrusted people could reach it, assume that its settings and pool login are known to others. Change that pool password, and any other account that used the same password.

**Corrected firmware:** a maintenance release is in development, with no release date yet. It will be published after installation, upgrade and recovery have been tested on a miner. Tested steps for existing installations will be published separately.

The release files on GitHub have not been changed, and their checksums remain valid. Unpublished test builds and the factory firmware were not checked, so treat them as possibly affected.

## Reporting a security problem

Please do not put details of a security problem in a public issue. Open an issue that says only that you want to report one privately, and wait for a reply.
