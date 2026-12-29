# sh sign.sh <module.ko> <kernel build tree>
# Appends a signature made with the private key of that kernel build.
"$2/scripts/sign-file" sha256 "$2/certs/signing_key.pem" "$2/certs/signing_key.x509" "$1"
