#include "auth.hpp"

#include <exception>
#include <string>

#include <userver/formats/json/serialize.hpp>
#include <userver/formats/json/value_builder.hpp>
#include <userver/server/http/http_method.hpp>
#include <userver/server/http/http_status.hpp>

#include "common.hpp"

namespace vyshmarket::orders {

namespace {

using userver::formats::json::Value;
using userver::formats::json::ValueBuilder;
using userver::server::http::HttpMethod;
using userver::server::http::HttpRequest;
using userver::server::http::HttpStatus;
using userver::storages::postgres::ClusterHostType;

// Пароль и соль генерирует БД (gen_random_uuid), в таблице только хэш.
const userver::storages::postgres::Query kRegister{R"(
WITH pw AS (
  SELECT substr(replace(gen_random_uuid()::text, '-', ''), 1, 10) AS p,
         replace(gen_random_uuid()::text, '-', '') AS salt
), ins AS (
  INSERT INTO users (username, role, salt, password_hash)
  SELECT $1::text, $2::text, salt, encode(sha256(convert_to(salt || p, 'UTF8')), 'hex')
  FROM pw
  ON CONFLICT (username) DO NOTHING
  RETURNING username
)
SELECT pw.p FROM pw, ins
)"};

const userver::storages::postgres::Query kCheckPassword{
    "SELECT (password_hash = encode(sha256(convert_to(salt || $2::text, 'UTF8')), 'hex')) AS ok "
    "FROM users WHERE username = $1::text AND role = $3::text"};

const userver::storages::postgres::Query kResetPassword{R"(
WITH pw AS (
  SELECT substr(replace(gen_random_uuid()::text, '-', ''), 1, 10) AS p,
         replace(gen_random_uuid()::text, '-', '') AS salt
), upd AS (
  UPDATE users
  SET salt = pw.salt,
      password_hash = encode(sha256(convert_to(pw.salt || pw.p, 'UTF8')), 'hex')
  FROM pw
  WHERE users.username = $1::text AND users.role = $2::text
  RETURNING users.username
)
SELECT pw.p FROM pw, upd
)"};

const userver::storages::postgres::Query kCreateSession{R"(
WITH t AS (
  SELECT replace(gen_random_uuid()::text, '-', '') ||
         replace(gen_random_uuid()::text, '-', '') AS token
), ins AS (
  INSERT INTO sessions (token_hash, username, role)
  SELECT encode(sha256(convert_to(token, 'UTF8')), 'hex'), $1::text, $2::text FROM t
  RETURNING token_hash
)
SELECT t.token FROM t, ins
)"};

const userver::storages::postgres::Query kSelectSession{
    "SELECT username, role FROM sessions "
    "WHERE token_hash = encode(sha256(convert_to($1::text, 'UTF8')), 'hex') "
    "AND expires_at > now()"};

const userver::storages::postgres::Query kDeleteSession{
    "DELETE FROM sessions "
    "WHERE token_hash = encode(sha256(convert_to($1::text, 'UTF8')), 'hex')"};

const userver::storages::postgres::Query kDeleteUserSessions{
    "DELETE FROM sessions WHERE username = $1::text"};

bool ParseBody(const HttpRequest& request, Value& out) {
  try {
    out = userver::formats::json::FromString(request.RequestBody());
    return out.IsObject();
  } catch (const std::exception&) {
    return false;
  }
}

std::string Str(const Value& json, const char* key) {
  const auto v = json[key];
  return v.IsString() ? v.As<std::string>() : std::string{};
}

bool ValidUsername(const std::string& s) {
  if (s.size() < 3 || s.size() > 32) return false;
  for (const char c : s) {
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
    if (!ok) return false;
  }
  return true;
}

bool ValidRole(const std::string& r) { return r == "buyer" || r == "seller"; }

std::string BearerToken(const HttpRequest& request) {
  const std::string& h = request.GetHeader("Authorization");
  constexpr std::string_view kPrefix = "Bearer ";
  if (h.size() <= kPrefix.size() || h.compare(0, kPrefix.size(), kPrefix) != 0)
    return {};
  return h.substr(kPrefix.size());
}

constexpr std::string_view kNoAccount = "Такого аккаунта не существует";

}  // namespace

std::string AuthHandler::HandleRequest(
    HttpRequest& request, userver::server::request::RequestContext&) const {
  const std::string& action = request.GetPathArg("action");
  const auto method = request.GetMethod();

  if (action == "verify" && method == HttpMethod::kGet) return Verify(request);
  if (method != HttpMethod::kPost)
    return Fail(request, HttpStatus::kMethodNotAllowed, "method_not_allowed",
                "Метод не поддерживается");
  if (action == "register") return Register(request);
  if (action == "login") return Login(request);
  if (action == "forgot") return Forgot(request);
  if (action == "logout") return Logout(request);
  return Fail(request, HttpStatus::kNotFound, "not_found", "Неизвестное действие");
}

std::string AuthHandler::Register(HttpRequest& request) const {
  Value json;
  if (!ParseBody(request, json))
    return Fail(request, HttpStatus::kBadRequest, "invalid_json",
                "Тело запроса должно быть корректным JSON");
  const std::string username = Str(json, "username");
  const std::string role = Str(json, "role");
  if (!ValidUsername(username))
    return Fail(request, HttpStatus::kBadRequest, "invalid_username",
                "Имя пользователя: 3–32 символа, латиница, цифры, «_», «-», «.»");
  if (!ValidRole(role))
    return Fail(request, HttpStatus::kBadRequest, "invalid_role",
                "Роль: buyer или seller");

  const auto res =
      pg_->Execute(ClusterHostType::kMaster, kRegister, username, role);
  if (res.IsEmpty())
    return Fail(request, HttpStatus::kConflict, "username_taken",
                "Это имя пользователя уже занято");

  ValueBuilder out;
  out["username"] = username;
  out["role"] = role;
  out["password"] = res.AsSingleRow<std::string>();
  return Reply(request, HttpStatus::kCreated, out.ExtractValue());
}

std::string AuthHandler::Login(HttpRequest& request) const {
  Value json;
  if (!ParseBody(request, json))
    return Fail(request, HttpStatus::kBadRequest, "invalid_json",
                "Тело запроса должно быть корректным JSON");
  const std::string username = Str(json, "username");
  const std::string password = Str(json, "password");
  const std::string role = Str(json, "role");
  if (!ValidRole(role) || username.empty())
    return Fail(request, HttpStatus::kNotFound, "account_not_found", kNoAccount);

  const auto res = pg_->Execute(ClusterHostType::kMaster, kCheckPassword,
                                username, password, role);
  if (res.IsEmpty())
    return Fail(request, HttpStatus::kNotFound, "account_not_found", kNoAccount);
  if (!res.Front()["ok"].As<bool>())
    return Fail(request, HttpStatus::kUnauthorized, "wrong_password",
                "Неверный пароль");

  const auto token = pg_->Execute(ClusterHostType::kMaster, kCreateSession,
                                  username, role)
                         .AsSingleRow<std::string>();
  ValueBuilder out;
  out["token"] = token;
  out["username"] = username;
  out["role"] = role;
  return Reply(request, HttpStatus::kOk, out.ExtractValue());
}

std::string AuthHandler::Forgot(HttpRequest& request) const {
  Value json;
  if (!ParseBody(request, json))
    return Fail(request, HttpStatus::kBadRequest, "invalid_json",
                "Тело запроса должно быть корректным JSON");
  const std::string username = Str(json, "username");
  const std::string role = Str(json, "role");
  if (!ValidRole(role) || username.empty())
    return Fail(request, HttpStatus::kNotFound, "account_not_found", kNoAccount);

  const auto res =
      pg_->Execute(ClusterHostType::kMaster, kResetPassword, username, role);
  if (res.IsEmpty())
    return Fail(request, HttpStatus::kNotFound, "account_not_found", kNoAccount);
  pg_->Execute(ClusterHostType::kMaster, kDeleteUserSessions, username);

  ValueBuilder out;
  out["username"] = username;
  out["role"] = role;
  out["password"] = res.AsSingleRow<std::string>();
  return Reply(request, HttpStatus::kOk, out.ExtractValue());
}

std::string AuthHandler::Logout(HttpRequest& request) const {
  const std::string token = BearerToken(request);
  if (!token.empty())
    pg_->Execute(ClusterHostType::kMaster, kDeleteSession, token);
  ValueBuilder out;
  out["ok"] = true;
  return Reply(request, HttpStatus::kOk, out.ExtractValue());
}

// Используется и браузером (проверка сессии), и nginx (auth_request).
// ?role=buyer|seller: если роль сессии другая, ответ 403.
std::string AuthHandler::Verify(HttpRequest& request) const {
  const std::string token = BearerToken(request);
  if (token.empty())
    return Fail(request, HttpStatus::kUnauthorized, "unauthorized",
                "Требуется вход");
  const auto res =
      pg_->Execute(ClusterHostType::kMaster, kSelectSession, token);
  if (res.IsEmpty())
    return Fail(request, HttpStatus::kUnauthorized, "unauthorized",
                "Сессия недействительна, войдите снова");

  const auto row = res.Front();
  const std::string username = row["username"].As<std::string>();
  const std::string role = row["role"].As<std::string>();
  const std::string& need = request.GetArg("role");
  if (!need.empty() && need != role)
    return Fail(request, HttpStatus::kForbidden, "forbidden",
                "Это действие недоступно для вашей роли");

  auto& response = request.GetHttpResponse();
  response.SetHeader(std::string_view{"X-User-Id"}, username);
  response.SetHeader(std::string_view{"X-User-Role"}, role);

  ValueBuilder out;
  out["username"] = username;
  out["role"] = role;
  return Reply(request, HttpStatus::kOk, out.ExtractValue());
}

}  // namespace vyshmarket::orders