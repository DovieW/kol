FROM golang:1.26-alpine@sha256:4d2cf55d41880773be5cf6ad35fbdd53d3555d44e476a7892594482eac973bbe AS build
WORKDIR /src
ENV CGO_ENABLED=0
COPY go.mod main.go main_test.go ./
RUN go test ./... && go build -trimpath -ldflags="-s -w" -o /kol-config .

FROM scratch
COPY --from=build /kol-config /kol-config
USER 65532:65532
EXPOSE 8080
ENTRYPOINT ["/kol-config"]
