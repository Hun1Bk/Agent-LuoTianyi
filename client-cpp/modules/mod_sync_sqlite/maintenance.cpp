#include "store.hpp"
#include <chrono>
#include <limits>
#include <stdexcept>
#include <agentluo/kernel/logger.hpp>
namespace agentluo::sync_core::sqlite {
namespace {
std::uintmax_t add_bytes(std::uintmax_t left, std::uintmax_t right) {
    if (right > std::numeric_limits<std::uintmax_t>::max() - left)
        throw std::overflow_error("cache byte count overflow");
    return left + right;
}
} // namespace
void Store::evict_after_commit() noexcept {
    // The transaction is durable. Maintenance can be retried by the next write
    // or an explicit quota operation without reporting this write as failed.
    try {
        evict();
    } catch (const std::exception& error) {
        try {
            log(LogLevel::Warning, "sync_sqlite",
                std::string("post-commit cache maintenance failed; retry on next write or quota operation: ") +
                    error.what());
        } catch (...) {
            // Logging must not change the outcome of a committed transaction.
        }
    } catch (...) {
        try {
            log(LogLevel::Warning, "sync_sqlite",
                "post-commit cache maintenance failed; retry on next write or quota operation");
        } catch (...) {
        }
    }
}
std::uintmax_t Store::file_bytes(const std::filesystem::path& path) {
    std::error_code error;
    const auto bytes = std::filesystem::file_size(path, error);
    return error ? 0 : bytes;
}
std::uintmax_t Store::database_bytes() const {
    const auto file = (root_ / "cache.db").string();
    return add_bytes(add_bytes(file_bytes(file), file_bytes(file + "-wal")), file_bytes(file + "-shm"));
}
std::uintmax_t Store::media_bytes() const {
    std::uintmax_t total{};
    // 媒体路径始终由本模块生成，逐文件计数包含孤儿，避免构造全目录路径集合。
    for (const auto& entry : std::filesystem::directory_iterator(media_root_))
        if (entry.is_regular_file())
            total = add_bytes(total, file_bytes(entry.path()));
    return total;
}
std::uintmax_t Store::total_bytes(std::uintmax_t media_bytes) const {
    return add_bytes(database_bytes(), media_bytes);
}
std::uintmax_t Store::total_bytes() const {
    return total_bytes(media_bytes());
}
std::uintmax_t Store::collect_orphans() {
    constexpr auto reference_grace = std::chrono::hours(24);
    auto media_bytes = this->media_bytes();
    auto total = total_bytes(media_bytes);
    std::vector<std::filesystem::path> batch;
    batch.reserve(128);
    auto collect = [&] {
        std::string sql = "SELECT DISTINCT path FROM media WHERE path IN (";
        for (std::size_t i = 0; i < batch.size(); ++i)
            sql += i ? ",?" : "?";
        sql += ")";
        std::vector<std::string> registered;
        {
            Statement rows(database_, sql.c_str());
            for (std::size_t i = 0; i < batch.size(); ++i)
                rows.bind(static_cast<int>(i + 1), batch[i].string());
            while (rows.step())
                registered.push_back(rows.text(0));
        }
        std::sort(registered.begin(), registered.end());
        for (const auto& path : batch) {
            if (std::binary_search(registered.begin(), registered.end(), path.string()))
                continue;
            if (total <= config.quota_bytes) {
                std::error_code time_error;
                const auto modified = std::filesystem::last_write_time(path, time_error);
                if (time_error || std::filesystem::file_time_type::clock::now() - modified < reference_grace)
                    continue;
            }
            const auto bytes = file_bytes(path);
            std::error_code error;
            std::filesystem::remove(path, error);
            if (error)
                throw std::runtime_error("cannot remove orphan cache file: " + error.message());
            total -= std::min(total, bytes);
            media_bytes -= std::min(media_bytes, bytes);
        }
        batch.clear();
    };
    for (const auto& entry : std::filesystem::directory_iterator(media_root_)) {
        if (!entry.is_regular_file())
            continue;
        batch.push_back(entry.path());
        if (batch.size() == 128)
            collect();
    }
    if (!batch.empty())
        collect();
    return media_bytes;
}
void Store::compact() {
    // A checkpoint may suffice. VACUUM only when free database pages exist.
    if (sqlite3_wal_checkpoint_v2(database_, nullptr, SQLITE_CHECKPOINT_TRUNCATE, nullptr, nullptr) != SQLITE_OK)
        throw std::runtime_error(sqlite3_errmsg(database_));
    bool free_pages{};
    {
        Statement pages(database_, "PRAGMA freelist_count");
        free_pages = pages.step() && pages.number(0) > 0;
    }
    if (!free_pages)
        return;
    exec("VACUUM");
    if (sqlite3_wal_checkpoint_v2(database_, nullptr, SQLITE_CHECKPOINT_TRUNCATE, nullptr, nullptr) != SQLITE_OK)
        throw std::runtime_error(sqlite3_errmsg(database_));
}
void Store::prune_history(bool for_quota, std::uintmax_t media_bytes) {
    for (;;) {
        std::int64_t count{}, bytes{};
        {
            Statement statement(database_, "SELECT COUNT(*),COALESCE(SUM(LENGTH(CAST(body AS BLOB))),0) FROM messages");
            if (statement.step()) {
                count = statement.number(0);
                bytes = statement.number(1);
            }
        }
        const bool over_capacity = count > static_cast<std::int64_t>(config.max_messages) ||
                                   bytes > static_cast<std::int64_t>(config.limits.history_bytes);
        if (!over_capacity &&
            (!for_quota || total_bytes(media_bytes) <= config.quota_bytes ||
             count <= static_cast<std::int64_t>(retain_messages_)))
            break;
        const auto target = over_capacity ? config.max_messages : retain_messages_;
        const auto excess = std::max<std::int64_t>(1, count - static_cast<std::int64_t>(target));
        const auto batch = std::min<std::int64_t>(excess, std::min<std::size_t>(prune_batch_, 128));
        std::vector<std::int64_t> victims;
        {
            Statement statement(database_,
                                "SELECT m.idx FROM messages m WHERE NOT EXISTS(SELECT 1 FROM media a "
                                "WHERE a.uuid=m.uuid AND a.purpose='assistant_tts') "
                                "AND NOT EXISTS(SELECT 1 FROM pending p WHERE "
                                "p.receipt='null' AND "
                                "(p.request_id=COALESCE(json_extract(m.body,'$.client_request_id'),'') OR "
                                "json_extract(p.body,'$.client_msg_id')=json_extract(m.body,'$.client_request_id') OR "
                                "json_extract(p.body,'$.payload.message_uuid')=m.uuid)) "
                                "ORDER BY CASE WHEN json_type(m.body,'$.timestamp') IN ('real','integer') THEN "
                                "json_extract(m.body,'$.timestamp') ELSE m.idx END ASC,m.idx ASC LIMIT ?");
            statement.bind(1, batch);
            while (statement.step())
                victims.push_back(statement.number(0));
        }
        // 总配额收缩保护关联历史；只有硬正文/条数上限才允许裁剪保护行，
        // 待确认请求与 TTS 文件本身始终独立保留。
        if (victims.empty() && over_capacity) {
            Statement statement(database_, "SELECT idx FROM messages ORDER BY idx ASC LIMIT ?");
            statement.bind(1, batch);
            while (statement.step())
                victims.push_back(statement.number(0));
        }
        if (victims.empty())
            break;
        {
            Transaction transaction(*this);
            for (auto index : victims) {
                Statement statement(database_, "DELETE FROM messages WHERE idx=?");
                statement.bind(1, index);
                statement.step();
                update_coverage({index - 1, index}, true);
            }
            transaction.commit();
        }
        if (for_quota)
            compact();
    }
}
void Store::prune_receipts(std::uintmax_t media_bytes) {
    while (total_bytes(media_bytes) > config.quota_bytes) {
        std::int64_t count{};
        {
            Statement statement(database_,
                                "SELECT COUNT(*) FROM pending WHERE receipt!='null'");
            if (statement.step())
                count = statement.number(0);
        }
        if (count <= static_cast<std::int64_t>(retain_receipts_))
            break;
        const auto batch = std::min<std::int64_t>(count - static_cast<std::int64_t>(retain_receipts_),
                                                  static_cast<std::int64_t>(prune_batch_));
        {
            Statement statement(
                database_,
                "DELETE FROM pending WHERE rowid IN (SELECT rowid FROM pending WHERE receipt!='null' ORDER BY rowid ASC LIMIT ?)");
            statement.bind(1, batch);
            statement.step();
        }
        compact();
    }
}
void Store::evict() {
    trim_confirmed();
    prune_history();
    auto media_bytes = collect_orphans();
    struct Entry {
        std::string uuid_, purpose_, epoch_, path_;
    };
    auto media_count = [&] {
        Statement statement(database_, "SELECT COUNT(*) FROM media");
        statement.step();
        return static_cast<std::size_t>(statement.number(0));
    };
    auto count = media_count();
    while (total_bytes(media_bytes) > config.quota_bytes || count > config.limits.media_count) {
        Entry row;
        {
            Statement statement(
                database_,
                "SELECT uuid,purpose,epoch,path FROM media WHERE purpose IN ('image','user_audio') ORDER BY "
                "last_used ASC LIMIT 1");
            if (!statement.step())
                break;
            row = {statement.text(0), statement.text(1), statement.text(2), statement.text(3)};
        }
        std::error_code error;
        const auto bytes = file_bytes(row.path_);
        std::filesystem::remove(row.path_, error);
        if (error)
            throw std::runtime_error("cache eviction failed: " + error.message());
        Statement statement(database_, "DELETE FROM media WHERE uuid=? AND purpose=? AND epoch=?");
        statement.bind(1, row.uuid_);
        statement.bind(2, row.purpose_);
        statement.bind(3, row.epoch_);
        statement.step();
        media_bytes -= std::min(media_bytes, bytes);
        --count;
    }
    if (total_bytes(media_bytes) <= config.quota_bytes)
        return;
    compact();
    prune_history(true, media_bytes);
    prune_receipts(media_bytes);
}

} // namespace agentluo::sync_core::sqlite
