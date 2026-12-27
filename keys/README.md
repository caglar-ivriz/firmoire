# Signing keys

`test_private.pem` is **public and worthless for security**. It only exists so that the
tests can sign packages. Anyone can sign with it.

For a product, create a key on a machine you trust and never commit it:

    openssl ecparam -name prime256v1 -genkey -noout -out my_key.pem
    make SIGNING_KEY=path/to/my_key.pem

The build signs packages with `SIGNING_KEY` and puts the matching public key into the
firmware. To replace a key, first ship firmware that trusts both:

    make SIGNING_KEY=old.pem TRUSTED_KEYS="old_public.pem new_public.pem"

Then sign with the new key, and later ship firmware that trusts only the new one. If a key
is stolen, the only remedy is new firmware without it.

To keep the private key off the build machine, build unsigned packages there and
sign them elsewhere with `tools/pack.py sign`. Or let a command sign, such as one that asks an HSM. That,
other schemes, and firmware without signatures: `GUIDE.md`, "Signatures".
