# winget package (template)

`winget` needs a manifest that points at a released installer and its SHA-256. After each release, copy these three files to
`manifests/a/akshsim1991/FeatherView/<version>/` in a fork of `microsoft/winget-pkgs`, fill in the version, the installer URL and hash
(the hash is also in `latest.json` of the release), and open a pull request. Until the installer is code-signed, Windows SmartScreen may warn.
