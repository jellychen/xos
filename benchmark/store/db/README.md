# SQLite ORM

包含 `<components/store/db/table.h>`，在目标中声明 `add_deps("store_db")`。模块自行实现映射、SQL 生成和资源管理，外部依赖只有 SQLite。

## 绑定对象

`struct` 和 `class` 的公开成员都可以用成员指针绑定。第一个列映射是主键，支持有符号整数和 `std::string`。插入时整数主键值为零会生成行 ID，文本主键直接使用对象中的值。`std::optional<T>` 对应可空列。

```cpp
struct Note {
    int id_ = 0;
    std::string title_;
};

auto db = XOS::Db::Database::OpenMemory();
const auto notes = db.MapTable(
    "notes",
    XOS::Db::Column("id", &Note::id_),
    XOS::Db::Column("title", &Note::title_).Unique());
db.InitializeTables(notes);
const auto ids = notes.InsertMany({Note{.title_ = "Write tests"}, Note{.title_ = "Ship"}});
const auto note = notes.First(XOS::Db::Equal(&Note::title_, "Write tests"));
const auto batch = notes.FindMany({ids[1], ids[0], 999});
```

私有成员可以由公开的 const getter 和 setter 绑定。对象需要能默认构造。保存时读取 getter，加载时调用 setter。带 getter/setter 的列可以直接用于过滤、排序和更新。

```cpp
auto db = XOS::Db::Database::OpenMemory();
const auto title = XOS::Db::Column("title", &PrivateNote::Title, &PrivateNote::SetTitle);
const auto notes = db.MapTable(
    "private_notes",
    XOS::Db::Column("id", &PrivateNote::Id, &PrivateNote::SetId),
    title);
db.InitializeTables(notes);
const auto matches = notes.Select(XOS::Db::Equal(title, "Write tests"));
```

## 读写与生命周期

- `Create`、`CreateIndex`、`Unique` 和 `References` 定义常用约束与索引。`InitializeTables` 原子创建第一版结构。用 `Initialize(version, callback)` 在持有写锁时执行版本迁移。回调收到旧版本，成功后才写入新版本。
- `Insert`、`InsertMany`、`Update`、`UpdateWhere`、`Upsert`、`Remove`、`RemoveWhere` 和 `Clear` 提供写入接口。`Find`、`Select`、`SelectPage`、`SelectOrdered`、`Count` 及 `Exists` 提供按主键查询、组合条件和分页。
- 用 `FindMany(keys)` 批量按主键读取。返回值与输入一一对应，找不到时返回 `std::nullopt`，重复键各自保留一份结果。跨多条语句的查询使用同一份数据库快照。大批整数键按主键次序访问数据库页，结果仍按输入顺序排列。
- 用 `First` 按主键顺序取第一个匹配对象。用 `ForEach` 逐条处理对象，回调返回 `false` 可提前结束。
- 在重复操作间复用表映射。连接自动复用近期的 ORM 预编译语句。`InsertMany` 支持容器和花括号列表，并在一次事务内完成整个批次。
- 用 `Database(path)` 或 `db.Open(path, options)` 打开文件。文件的父目录须存在。`OpenMemory()` 创建内存库。`OpenOptions` 支持只读、锁超时和 WAL。默认打开外键约束和 `synchronous=FULL`。
- `InTransaction` 延迟取得写锁，支持嵌套保存点和异常回滚。在最外层用 `InWriteTransaction` 执行先读后写的事务，回调开始前先取得写锁，避免 WAL 读快照在升级为写事务时已经过期。嵌套调用继承外层事务的锁行为，只读连接会抛出带 `SQLITE_READONLY` 的 `SqlError`。
- `Flush` 对已提交的写入执行完整 WAL 检查点，锁未释放时会返回错误。`Close` 要求事务和语句先结束。`Destroy(path)` 删除已关闭的库，调用方须保证其他进程已经关闭文件并在删除期间停止打开它。
- 迁移和事务回调中的事务边界由 ORM 管理。即使提前预编译了 `COMMIT`、`ROLLBACK` 或保存点命令，回调中执行时也会报错。多线程应用可由各工作线程持有自己的数据库连接，共享连接时需要把整次事务和语句使用串行化。
- `SqlError` 提供 `Code()`、`ExtendedCode()` 和 `Operation()`。`Execute`、`Prepare`、`Query`、`QueryOne` 和 `ForEach` 支持参数化 SQL，可用于复杂联表、自定义表达式及迁移。

## 构建

在完整工程中用 `xmake f --store_db=y` 加入 SQLite 目标。LevelDB 由 `--local_store` 独立控制。跨平台项目请先查看[平台选择和能力查询](../README.md)。启用原生后端后，可从仓库根单独构建 ORM 并运行样例。

```sh
xmake f -y --store_db_only=y
xmake build store_db_example
xmake run store_db_example
```

也可以从模块目录单独配置和编译。

```sh
xmake f -P components/store/db -y
xmake build -P components/store/db store_db
```

## 安装 SDK

从仓库根目录安装 Release 版。安装目录包含 C++ 头文件、静态库和 CMake 导入配置，可整体移动到其他路径。

```sh
xmake f -y -m release --store_db_only=y
xmake build store_db
xmake install --installdir=/path/to/sdk store_db
```

下游以安装路径作为 `CMAKE_PREFIX_PATH`。选择与 SDK 匹配的架构、工具链和 C++ 运行时。

```cmake
find_package(NXRStoreDb 0.1 CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE NXR::store_db)
```

`NXRStoreDb_BACKEND` 标识安装模式。`bundled` 随 SDK 提供 SQLite 静态库，`system` 通过 CMake 查找目标系统的 SQLite 3.37 或更新版本，`unsupported` 只提供能力查询，无需 SQLite 或线程库。

独立安装验收会移动安装目录，用 CMake 构建并运行样例或能力查询，再验证卸载。

```sh
python3 benchmark/run-clean.py -y --store_db_only=y -- python3 benchmark/store/db/sdk/check-sdk.py
```

## 回归与基准

使用独立临时目录运行回归。

```sh
python3 benchmark/run-clean.py -y --store_db_only=y -- xmake test store_db_tests/store_db
```

性能基准使用内存库，分别测量 30,000 行的批量写入、逐键查询和全表映射。

```sh
xmake f -y -m release --store_db_only=y
xmake build store_db_bench
xmake run store_db_bench
```

文件库基准在 25 万行中查询 3 万个随机主键，并比较四连接 WAL 先读后写事务的吞吐、重试次数和延迟分位数。

```sh
python3 benchmark/run-clean.py -y -m release --store_db_only=y -- sh -c \
    'xmake build store_db_workload_bench && xmake run store_db_workload_bench'
```

设计参考 [SQLiteCpp](https://github.com/SRombauts/SQLiteCpp) 的预编译语句与 RAII，以及 [sqlite_orm](https://github.com/fnc12/sqlite_orm) 的成员指针映射。
