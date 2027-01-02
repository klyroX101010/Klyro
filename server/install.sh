#!/usr/bin/env bash
set -euo pipefail

readonly install_root=/opt/klyro
readonly service_name=klyro
readonly service_file=/etc/systemd/system/klyro.service
readonly config_file=/etc/klyro/klyro.env
readonly repository=klyroX101010/Klyro
readonly release_tag="${KLYRO_RELEASE_TAG:-server-latest}"
domain="${KLYRO_DOMAIN:-}"

fail() {
    printf 'Klyro installer: %s\n' "$*" >&2
    exit 1
}

require_root() {
    [[ "$(id -u)" -eq 0 ]] || fail "run with sudo or as root"
}

set_link() {
    local target="$1"
    local link="$2"
    local temporary="${link}.new"
    rm -f -- "$temporary"
    ln -s -- "$target" "$temporary"
    mv -Tf -- "$temporary" "$link"
}

rollback() {
    local current previous
    current="$(readlink -f "$install_root/current" 2>/dev/null || true)"
    previous="$(readlink -f "$install_root/previous" 2>/dev/null || true)"
    [[ -n "$previous" && -d "$previous" ]] || fail "no previous release is available"

    systemctl stop "$service_name" 2>/dev/null || true
    set_link "$previous" "$install_root/current"
    if [[ -n "$current" && -d "$current" ]]; then
        set_link "$current" "$install_root/previous"
    fi
    install -D -m 0644 "$install_root/current/klyro-commit" \
        /usr/local/share/klyro/klyro-commit
    systemctl restart "$service_name" ||
        fail "rollback was switched, but the service did not restart; inspect journalctl -u $service_name"
    printf 'Klyro rolled back to %s\n' "$(cat "$install_root/current/klyro-commit")"
}

require_root

if [[ "${1:-}" == "--rollback" ]]; then
    rollback
    exit 0
elif [[ $# -gt 0 ]]; then
    fail "usage: $0 [--rollback]"
fi

[[ "$release_tag" =~ ^[A-Za-z0-9._-]+$ ]] || fail "invalid KLYRO_RELEASE_TAG"
[[ -f /etc/os-release ]] || fail "only Debian or Ubuntu Linux is supported"
# shellcheck disable=SC1091
source /etc/os-release
case "${ID:-} ${ID_LIKE:-}" in
    *debian*|*ubuntu*) ;;
    *) fail "only Debian or Ubuntu Linux is supported" ;;
esac
[[ "$(uname -m)" == "x86_64" ]] || fail "the published server build requires x86_64"
command -v systemctl >/dev/null 2>&1 || fail "systemd is required"
command -v apt-get >/dev/null 2>&1 || fail "apt-get is required"

if [[ ! -f "$config_file" && -z "$domain" && -t 0 ]]; then
    read -r -p "Domain for automatic HTTPS with Caddy (leave empty to configure later): " domain
fi
if [[ -n "$domain" ]]; then
    [[ "$domain" =~ ^[A-Za-z0-9]([A-Za-z0-9-]*[A-Za-z0-9])?(\.[A-Za-z0-9]([A-Za-z0-9-]*[A-Za-z0-9])?)+$ ]] ||
        fail "KLYRO_DOMAIN must be a fully qualified domain name, such as api.example.com"
fi

apt-get update
ssl_package=libssl3
if apt-cache show libssl3t64 >/dev/null 2>&1; then
    ssl_package=libssl3t64
fi
apt-get install -y ca-certificates curl tar coreutils "$ssl_package" libsqlite3-0 libpq5

temp_dir="$(mktemp -d)"
stage_dir=""
cleanup() {
    rm -rf -- "$temp_dir"
    if [[ -n "$stage_dir" ]]; then
        rm -rf -- "$stage_dir"
    fi
}
trap cleanup EXIT

release_url="https://github.com/${repository}/releases/download/${release_tag}"
archive_name=klyro-server-linux-x64.tar
curl --fail --location --retry 3 --silent --show-error \
    "$release_url/$archive_name" -o "$temp_dir/$archive_name"
curl --fail --location --retry 3 --silent --show-error \
    "$release_url/$archive_name.sha256" -o "$temp_dir/$archive_name.sha256"
(cd "$temp_dir" && sha256sum --check "$archive_name.sha256")

mkdir -p "$install_root/releases" /etc/klyro /var/lib/klyro/assets
stage_dir="$(mktemp -d "$install_root/releases/.staging.XXXXXXXX")"
tar --extract --file "$temp_dir/$archive_name" --directory "$stage_dir" \
    --no-same-owner --no-same-permissions
[[ -x "$stage_dir/klyro-backend" ]] || fail "release archive has no executable server"
[[ -d "$stage_dir/web" && -d "$stage_dir/migrations" &&
   -d "$stage_dir/migrations_postgres" &&
   -x "$stage_dir/bin/klyro" &&
   -f "$stage_dir/systemd/klyro.service" &&
   -f "$stage_dir/install.sh" ]] || fail "release archive is incomplete"
httplib_libraries=("$stage_dir"/lib/libcpp-httplib.so.*)
[[ -f "${httplib_libraries[0]:-}" ]] ||
    fail "release archive is missing the cpp-httplib runtime library"
commit="$(cat "$stage_dir/klyro-commit")"
[[ "$commit" =~ ^[[:xdigit:]]{7,64}$ ]] || fail "release archive has an invalid commit"

release_dir="$install_root/releases/$commit-$(date -u +%Y%m%d%H%M%S)-$$"
mv -- "$stage_dir" "$release_dir"
stage_dir=""
chmod -R a-w "$release_dir"

if ! getent passwd klyro >/dev/null; then
    useradd --system --home-dir /var/lib/klyro --shell /usr/sbin/nologin klyro
fi
chown -R root:klyro "$release_dir"
chown -R klyro:klyro /var/lib/klyro
chown root:klyro "$install_root" "$install_root/releases"
chmod 0750 "$install_root" "$install_root/releases" "$release_dir"
chmod 0750 "$release_dir/klyro-backend"
if [[ ! -e "$config_file" ]]; then
    cat > "$config_file" <<'ENV'
KLYRO_HOST=127.0.0.1
KLYRO_PORT=8080
KLYRO_DATABASE=/var/lib/klyro/klyro.sqlite
KLYRO_DATABASE_URL=
KLYRO_DATABASE_POOL_SIZE=5
KLYRO_ASSETS=/var/lib/klyro/assets
KLYRO_MIGRATIONS=/opt/klyro/current/migrations
KLYRO_WEB=/opt/klyro/current/web
KLYRO_REDIS_URL=
PUBLIC_BASE_URL=https://example.invalid
ENV
    instance_suffix="$(od -An -N6 -tx1 /dev/urandom | tr -d ' \n')"
    printf 'KLYRO_INSTANCE_ID=%s-%s\n' "$(hostname)" "$instance_suffix" >> "$config_file"
    chmod 0640 "$config_file"
fi

chown root:klyro "$config_file"
chmod 0640 "$config_file"
install -m 0644 "$release_dir/systemd/klyro.service" "$service_file"
install -D -m 0755 "$release_dir/install.sh" /usr/local/sbin/klyro-install
install -D -m 0755 "$release_dir/bin/klyro" /usr/local/bin/klyro
install -D -m 0644 "$release_dir/klyro-commit" /usr/local/share/klyro/klyro-commit
systemctl daemon-reload

old_release="$(readlink -f "$install_root/current" 2>/dev/null || true)"
if [[ -n "$old_release" && -d "$old_release" ]]; then
    set_link "$old_release" "$install_root/previous"
fi
set_link "$release_dir" "$install_root/current"

if systemctl is-active --quiet "$service_name"; then
    if ! systemctl restart "$service_name"; then
        set_link "$old_release" "$install_root/current"
        systemctl restart "$service_name" || true
        fail "new release failed to start; the previous release was restored"
    fi
else
    if ! systemctl enable --now "$service_name"; then
        if [[ -n "$old_release" && -d "$old_release" ]]; then
            set_link "$old_release" "$install_root/current"
            systemctl restart "$service_name" || true
        fi
        fail "server failed to start; inspect journalctl -u $service_name"
    fi
fi

server_port="$(sed -n 's/^KLYRO_PORT=//p' "$config_file" | tail -n 1)"
server_port="${server_port//\"/}"
server_port="${server_port//\'/}"
server_port="${server_port:-8080}"
if [[ ! "$server_port" =~ ^[0-9]{1,5}$ ]]; then
    fail "KLYRO_PORT in $config_file must be an integer from 1 to 65535"
fi
server_port_number=$((10#$server_port))
if (( server_port_number < 1 || server_port_number > 65535 )); then
    fail "KLYRO_PORT in $config_file must be an integer from 1 to 65535"
fi
ready=0
for attempt in {1..20}; do
    if systemctl is-active --quiet "$service_name" &&
       curl --fail --silent --max-time 2 \
           "http://127.0.0.1:${server_port_number}/ready" >/dev/null; then
        ready=1
        break
    fi
    sleep 1
done
if [[ "$ready" -ne 1 ]]; then
    systemctl stop "$service_name" 2>/dev/null || true
    if [[ -n "$old_release" && -d "$old_release" ]]; then
        set_link "$old_release" "$install_root/current"
        systemctl restart "$service_name" || true
    fi
    fail "server did not become ready; inspect journalctl -u $service_name"
fi

printf 'Klyro %s is installed and running.\n' "$commit"
printf 'Configuration: %s\n' "$config_file"
printf 'Health check: curl http://127.0.0.1:%s/ready\n' "$server_port_number"
printf 'Dashboard: klyro\n'
printf 'Rollback: sudo /usr/local/sbin/klyro-install --rollback\n'
if [[ -n "$domain" ]]; then
    /usr/local/bin/klyro setup --domain "$domain"
fi
