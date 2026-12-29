FROM golang:1.26.12-alpine@sha256:4d2cf55d41880773be5cf6ad35fbdd53d3555d44e476a7892594482eac973bbe AS build
WORKDIR /src
ENV CGO_ENABLED=0
COPY go.mod go.sum *.go dashboard.html ./
RUN mkdir /data && chown 65532:65532 /data
RUN go mod download && go mod verify && go vet ./... && go test -mod=readonly ./... && go build -mod=readonly -trimpath -ldflags="-s -w" -o /kol-config .

FROM scratch
COPY --from=build /etc/ssl/certs/ca-certificates.crt /etc/ssl/certs/ca-certificates.crt
COPY --from=build /kol-config /kol-config
COPY --from=build --chown=65532:65532 /data /data
USER 65532:65532
EXPOSE 8080 8081
ENTRYPOINT ["/kol-config"]
