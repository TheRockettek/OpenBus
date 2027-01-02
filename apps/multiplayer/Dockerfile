FROM node:22-alpine AS viewer
WORKDIR /web
COPY web/package.json web/package-lock.json ./
RUN npm ci
COPY web/index.html web/vite.config.js ./
COPY web/src/ ./src/
RUN npm run build

FROM golang:1.25-alpine AS relay
WORKDIR /src
COPY go.mod go.sum ./
RUN go mod download
COPY *.go ./
RUN CGO_ENABLED=0 go build -mod=readonly -trimpath -o /multiplayer .

FROM alpine:3.22
WORKDIR /app
COPY --from=relay /multiplayer ./multiplayer
COPY --from=viewer /web/dist/ ./web/dist/
USER 65534:65534
EXPOSE 8080
ENTRYPOINT ["/app/multiplayer"]
CMD ["-listen", ":8080"]
