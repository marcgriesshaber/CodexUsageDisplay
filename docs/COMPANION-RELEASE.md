# Signed companion releases

The host and firmware use separate signed manifests, but they must ship together from the same commit at the same stable tag. An updated display requests that exact companion tag, not the current Latest. Prepare the final `CodexMeter-Setup.zip` from the exact reviewed release commit using `python scripts/package-setup.py DIST --commit COMMIT`. Use the release's bare numeric tag and title (for example `1.2.3`, not `v1.2.3`) and embed the same version in the firmware image. Do not rebuild or edit the archive after this point.

```sh
python scripts/companion-manifest.py "$TAG" DIST/CodexMeter-Setup.zip DIST/companion-manifest.json
# Authorized offline signing step only; private key stays off GitHub and user devices.
openssl dgst -sha256 -sign "$KEY" -out DIST/companion-manifest.sig DIST/companion-manifest.json
openssl dgst -sha256 -verify firmware/ota-release-public.pem -signature DIST/companion-manifest.sig DIST/companion-manifest.json
```

The project P-256 public key is pinned in the verified installer. The signature covers canonical JSON binding the repository, exact tag, filename, size and SHA-256. Include the unchanged archive, its SHA-256 sidecar and both `companion-manifest.*` files in the same release. A legacy USB package, the firmware manifest, or an archive checksum alone does not authorize a companion update. Validate on a draft first; publication and selection as GitHub Latest are separate owner actions. After an authorized regular release verify `/releases/latest` points to that tag. Do not promote unsigned firmware or bypass pending hardware acceptance.