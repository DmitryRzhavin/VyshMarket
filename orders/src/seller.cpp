#include "seller.hpp"

#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <system_error>

#include <userver/formats/common/type.hpp>
#include <userver/formats/json/value_builder.hpp>
#include <userver/server/http/http_status.hpp>

#include "common.hpp"

namespace vyshmarket::orders {

namespace {

namespace fs = std::filesystem;
using userver::formats::json::ValueBuilder;
using userver::server::http::HttpRequest;
using userver::server::http::HttpStatus;
using userver::storages::postgres::ClusterHostType;

constexpr std::size_t kMaxImageBytes = 20u * 1024u * 1024u;
constexpr std::size_t kMaxNameChars = 60;
constexpr std::size_t kMaxDescriptionChars = 70;
constexpr std::int64_t kMaxPriceCents = 1'000'000'000;
const fs::path kUploadDir = "/app/uploads/products";

const userver::storages::postgres::Query kInsertProduct{
    "INSERT INTO products (id, seller_id, name, description, price_cents) "
    "VALUES (nextval('product_id_seq')::int, $1, $2, $3, $4) RETURNING id"};

const userver::storages::postgres::Query kHardDelete{
    "DELETE FROM products WHERE id = $1"};

const userver::storages::postgres::Query kSoftDelete{
    "UPDATE products SET deleted_at = now() "
    "WHERE id = $1 AND seller_id = $2 AND deleted_at IS NULL"};

const userver::storages::postgres::Query kSalesTotals{R"(
SELECT COALESCE(SUM(amount_cents) FILTER (WHERE status = 'PAID'), 0)::bigint AS revenue_cents,
       COALESCE(SUM(quantity) FILTER (WHERE status = 'PAID'), 0)::bigint AS items_sold,
       COALESCE(SUM(quantity) FILTER (WHERE status = 'CANCELLED'), 0)::bigint AS items_cancelled,
       COUNT(*) FILTER (WHERE status = 'PAID')::bigint AS orders_paid,
       COUNT(*) FILTER (WHERE status = 'NEW')::bigint AS orders_pending
FROM orders WHERE seller_id = $1
)"};

const userver::storages::postgres::Query kSalesList{R"(
SELECT id::text AS id, user_id, product_id, product_name, quantity, amount_cents,
       status, reason,
       to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD"T"HH24:MI:SS"Z"') AS created_at
FROM orders WHERE seller_id = $1 ORDER BY created_at DESC LIMIT 200
)"};

std::size_t Utf8Length(const std::string& s) {
  std::size_t n = 0;
  for (const unsigned char c : s)
    if ((c & 0xC0) != 0x80) ++n;
  return n;
}

std::string Trim(const std::string& s) {
  const auto begin = s.find_first_not_of(" \t\r\n");
  if (begin == std::string::npos) return {};
  const auto end = s.find_last_not_of(" \t\r\n");
  return s.substr(begin, end - begin + 1);
}

// Расширение по сигнатуре файла: "png", "jpg" или пусто.
std::string DetectImageExt(const std::string& d) {
  static const unsigned char kPng[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
  if (d.size() >= 8 && std::memcmp(d.data(), kPng, 8) == 0) return "png";
  if (d.size() >= 3 && static_cast<unsigned char>(d[0]) == 0xFF &&
      static_cast<unsigned char>(d[1]) == 0xD8 &&
      static_cast<unsigned char>(d[2]) == 0xFF)
    return "jpg";
  return {};
}

void RemoveImages(std::int32_t id) {
  for (const char* ext : {"png", "jpg"}) {
    std::error_code ec;
    fs::remove(kUploadDir / (std::to_string(id) + "." + ext), ec);
  }
}

bool ParseInt64(const std::string& s, std::int64_t& out) {
  if (s.empty()) return false;
  try {
    std::size_t pos = 0;
    out = std::stoll(s, &pos);
    return pos == s.size();
  } catch (const std::exception&) {
    return false;
  }
}

}  // namespace

// ---------------- POST /seller/product ----------------

std::string SellerProductCreateHandler::HandleRequest(
    HttpRequest& request, userver::server::request::RequestContext&) const {
  const std::string seller = request.GetHeader(kUserHeader);
  if (!ValidUserId(seller))
    return Fail(request, HttpStatus::kBadRequest, "invalid_user",
                "Заголовок X-User-Id обязателен");

  const std::string name = Trim(request.GetArg("name"));
  const std::string description = Trim(request.GetArg("description"));
  std::int64_t price = 0;

  if (name.empty() || Utf8Length(name) > kMaxNameChars)
    return Fail(request, HttpStatus::kBadRequest, "invalid_name",
                "Название обязательно (до 60 символов)");
  if (Utf8Length(description) > kMaxDescriptionChars)
    return Fail(request, HttpStatus::kBadRequest, "invalid_description",
                "Описание не длиннее 70 символов");
  if (!ParseInt64(request.GetArg("price_cents"), price) || price < 1 ||
      price > kMaxPriceCents)
    return Fail(request, HttpStatus::kBadRequest, "invalid_price",
                "Цена должна быть положительным числом");

  const std::string& body = request.RequestBody();
  std::string ext;
  if (!body.empty()) {
    if (body.size() > kMaxImageBytes)
      return Fail(request, HttpStatus::kBadRequest, "invalid_image",
                  "Не удалось загрузить это фото");
    ext = DetectImageExt(body);
    if (ext.empty())
      return Fail(request, HttpStatus::kBadRequest, "invalid_image",
                  "Фото должно быть в формате PNG или JPEG");
  }

  const auto id = pg_->Execute(ClusterHostType::kMaster, kInsertProduct, seller,
                               name, description, price)
                      .AsSingleRow<std::int32_t>();

  if (!ext.empty()) {
    std::error_code ec;
    fs::create_directories(kUploadDir, ec);
    std::ofstream out(kUploadDir / (std::to_string(id) + "." + ext),
                      std::ios::binary);
    out.write(body.data(), static_cast<std::streamsize>(body.size()));
    out.close();
    if (!out) {
      RemoveImages(id);
      pg_->Execute(ClusterHostType::kMaster, kHardDelete, id);
      return Fail(request, HttpStatus::kInternalServerError, "image_save_failed",
                  "Не удалось сохранить фото");
    }
  }

  ValueBuilder res;
  res["id"] = id;
  res["seller_id"] = seller;
  res["name"] = name;
  res["description"] = description;
  res["price_cents"] = price;
  return Reply(request, HttpStatus::kCreated, res.ExtractValue());
}

// ---------------- DELETE /seller/product/{id} ----------------

std::string SellerProductDeleteHandler::HandleRequest(
    HttpRequest& request, userver::server::request::RequestContext&) const {
  const std::string seller = request.GetHeader(kUserHeader);
  if (!ValidUserId(seller))
    return Fail(request, HttpStatus::kBadRequest, "invalid_user",
                "Заголовок X-User-Id обязателен");

  std::int64_t id64 = 0;
  if (!ParseInt64(request.GetPathArg("id"), id64) || id64 < 1 ||
      id64 > 2'000'000'000)
    return Fail(request, HttpStatus::kBadRequest, "invalid_id",
                "Некорректный id товара");
  const auto id = static_cast<std::int32_t>(id64);

  const auto res =
      pg_->Execute(ClusterHostType::kMaster, kSoftDelete, id, seller);
  if (res.RowsAffected() == 0)
    return Fail(request, HttpStatus::kNotFound, "product_not_found",
                "Товар не найден");
  RemoveImages(id);

  ValueBuilder out;
  out["ok"] = true;
  out["id"] = id;
  return Reply(request, HttpStatus::kOk, out.ExtractValue());
}

// ---------------- GET /seller/sales ----------------

std::string SellerSalesHandler::HandleRequest(
    HttpRequest& request, userver::server::request::RequestContext&) const {
  const std::string seller = request.GetHeader(kUserHeader);
  if (!ValidUserId(seller))
    return Fail(request, HttpStatus::kBadRequest, "invalid_user",
                "Заголовок X-User-Id обязателен");

  const auto totals_res =
      pg_->Execute(ClusterHostType::kMaster, kSalesTotals, seller);
  const auto t = totals_res.Front();
  ValueBuilder totals;
  totals["revenue_cents"] = t["revenue_cents"].As<std::int64_t>();
  totals["items_sold"] = t["items_sold"].As<std::int64_t>();
  totals["items_cancelled"] = t["items_cancelled"].As<std::int64_t>();
  totals["orders_paid"] = t["orders_paid"].As<std::int64_t>();
  totals["orders_pending"] = t["orders_pending"].As<std::int64_t>();

  const auto rows = pg_->Execute(ClusterHostType::kMaster, kSalesList, seller);
  ValueBuilder sales{userver::formats::common::Type::kArray};
  for (const auto& row : rows) {
    ValueBuilder s;
    s["id"] = row["id"].As<std::string>();
    s["user_id"] = row["user_id"].As<std::string>();
    s["product_id"] = row["product_id"].As<std::int32_t>();
    s["product_name"] = row["product_name"].As<std::string>();
    s["quantity"] = row["quantity"].As<std::int32_t>();
    s["amount_cents"] = row["amount_cents"].As<std::int64_t>();
    s["status"] = row["status"].As<std::string>();
    const auto reason = row["reason"].As<std::optional<std::string>>();
    if (reason) s["reason"] = *reason;
    s["created_at"] = row["created_at"].As<std::string>();
    sales.PushBack(ValueBuilder{s.ExtractValue()});
  }

  ValueBuilder out;
  out["totals"] = totals.ExtractValue();
  out["sales"] = sales.ExtractValue();
  return Reply(request, HttpStatus::kOk, out.ExtractValue());
}

}  // namespace vyshmarket::orders
