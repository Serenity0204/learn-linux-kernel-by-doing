# An image with one static program in it: no shell, no libc, no package manager.
FROM scratch
COPY server /server
USER 65532:65532
ENTRYPOINT ["/server"]
