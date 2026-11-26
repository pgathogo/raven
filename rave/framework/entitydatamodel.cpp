#include <QDebug>
#include "entitydatamodel.h"
#include "baseentity.h"
#include "manytomany.h"
#include "../utils/tools.h"
#include "../framework/ravenexception.h"
#include "../security/authentication.h"

EntityModel::EntityModel()
    :mEntity{nullptr}
{
}

EntityModel::~EntityModel()
{
    mEntities.clear();
    clear();
}

EntityModel::EntityModel(std::shared_ptr<BaseEntity> entity)
    :mEntity{std::move(entity)}
{
    setHeader();
}

void EntityModel::setHeader()
{
    this->setHorizontalHeaderLabels(mEntity->tableHeaders());
}

void EntityModel::addEntity(std::shared_ptr<BaseEntity> entity)
{
    addRow(entity->tableViewColumns());
    std::string key = entity->searchColumn();

     // TODO:: we need a way to check that key is not empty!!
    EntityRecord record = make_tuple(key, std::move(entity));
    mEntities.push_back(std::move(record));
}

void EntityModel::add_entity(std::shared_ptr<BaseEntity> entity)
{
//    BaseEntity* be = entity.get();
//    addRow(be->tableViewColumns());

    addRow(entity->tableViewColumns());

    std::string key = entity->searchColumn();
    // we need a way to check that key is not empty!!
    EntityRecord record = make_tuple(key, std::move(entity));
    mEntities.push_back(std::move(record));
}

void EntityModel::addRow(const std::vector<std::string> entity_cols)
{
    QList<QStandardItem*> view_names;
    for (std::string c : entity_cols)
        view_names << new QStandardItem(QString::fromStdString(c));
    appendRow(view_names);
}

/*
BaseEntity* EntityModel::findEntityByNameX(const std::string name)
{
    BaseEntity* be = nullptr;

    for (auto& record : mEntities){
        auto key = std::get<0>(record);
        if (std::get<0>(record) == name){
            be = std::get<1>(record).get();
            break;
        }

    }

    return be;
}
*/

std::shared_ptr<BaseEntity> EntityModel::findEntityByName(const std::string name)
{
    //auto be = std::make_shared<BaseEntity>();
    //be = nullptr;

    for (auto& record: mEntities){
         const auto& [entity_name, entity] = record;
        if (entity_name == name){
            return entity;
            //break;
        }
    }

    return nullptr;
}

/*
BaseEntity* EntityModel::find_entity_by_id(int id)
{
    BaseEntity* be = nullptr;

    for (auto& record : mEntities){
        const auto& [name, entity] = record;
        if (entity->id() == id)
                return entity.get();
    }

    return be;
}
*/

std::shared_ptr<BaseEntity> EntityModel::find_entity_by_id(int id)
{

    for (auto& record : mEntities){
        const auto& [name, entity] = record;
        if (entity->id() == id){
                return entity;
        }

    }

    return nullptr;
}


void EntityModel::deleteFromModel()
{
    mEntities.erase(std::remove_if(
                         mEntities.begin(), mEntities.end(),
                         [](const EntityRecord& er){
                        return (std::get<1>(er)->dbAction() == DBAction::dbaDELETE);
    }), mEntities.end());
}


bool EntityModel::removeRows(int position, int rows, const QModelIndex &parent)
{
    if (parent.isValid())
        return false;  // Not handling child items for simplicity

    // if ( position < 0 || position + rows > m_data.size())
    //     return false; // out of bounds

    beginRemoveRows(QModelIndex(), position, position+rows-1);

    // for (int i = 0; i < rows; ++i) {
    //     m_data.removeAt(position);
    // }

    mEntities.erase(mEntities.begin()+position);


    endRemoveRows();

    return true;
}


void EntityModel::clearEntities()
{
    clear();
    mEntities.clear();
    setHeader();
}

IteratorEntityRecords EntityModel::vecBegin()
{
    return mEntities.begin();
}

IteratorEntityRecords EntityModel::vecEnd()
{
    return mEntities.end();
}

size_t EntityModel::entitiesCount()
{
    return mEntities.size();
}

std::vector<EntityRecord> const& EntityModel::modelEntities() const
{
    return mEntities;
}

std::vector<EntityRecord> const& EntityModel::temp_entities() const
{
    return m_temp_entities;
}

void EntityModel::append_temp(EntityRecord er)
{
    m_temp_entities.push_back(std::move(er));
}

void EntityModel::move_to_temp()
{
    auto it = mEntities.begin();

    while(mEntities.size() > 0) {
        m_temp_entities.push_back(std::move(*it));
        mEntities.erase(it);
        it = mEntities.begin();
    }
}

void EntityModel::move_from_temp()
{
    auto it = m_temp_entities.begin();
    while(m_temp_entities.size() > 0) {
        mEntities.push_back(std::move(*it));
        m_temp_entities.erase(it);
        it = m_temp_entities.begin();
    }
}

void EntityModel::filter_by(std::tuple<std::string, std::string> search_item)
{
    bool found=false;
    const std::string field_name = std::get<0>(search_item);
    const std::string search_char = std::get<1>(search_item);

    auto it = m_temp_entities.begin();
    while(it != m_temp_entities.end()){
        const auto& [k, v] = *it;
        for (const auto& [name, field] : v->fields()){
            if (name == field_name){
                std::string fv = field->valueToString();
                if (fv.compare(0,1, search_char) == 0){
                    found = true;
                    break;
                }
            }
        }

        if (found){
            mEntities.push_back(std::move(*it));
            m_temp_entities.erase(it);
            found = false;
        }else{
            ++it;
        }

    }
}

std::string EntityModel::entityTableName() const
{
    return mEntity->tableName();
}

std::shared_ptr<BaseEntity> EntityModel::getEntity()
{
    return mEntity;
}

std::shared_ptr<BaseEntity> EntityModel::get_entity_at(int index)
{
    return std::get<1>(mEntities.at(index)) ;
}

void EntityModel::set_entity(std::shared_ptr<BaseEntity> entity)
{
    mEntity = std::move(entity);
}

std::shared_ptr<BaseEntity> const& EntityModel::get_entity() const
{
    return mEntity;
}

std::shared_ptr<BaseEntity> EntityModel::firstEntity()
{
    return std::get<1>(mEntities[0]);
}

std::list<std::string> EntityModel::keys()
{
    std::list<std::string> keys;

    for (auto& [key, val] : modelEntities()){
        keys.push_back(key);
    }

    return keys;
}

std::size_t EntityModel::temp_size()
{
    return m_temp_entities.size();
}

std::shared_ptr<BaseEntity> EntityModel::get_entity_at_row(int row)
{
    if (row > mEntities.size())
        return nullptr;

    return std::get<1>(mEntities.at(row));
}

/* ----------- EntityDataModel ------------------ */

EntityDataModel::EntityDataModel()
    : EntityModel()
     ,m_relation_mapper{nullptr}
{
    dbManager = std::make_unique<PostgresDatabaseManager>();
    m_relation_mapper = std::make_unique<FRAMEWORK::RelationMapper>(this);
}

EntityDataModel::EntityDataModel(Authentication& auth)
    : EntityModel()
    ,m_relation_mapper{nullptr}
{
    dbManager = auth.connect_to_server();
    m_relation_mapper = std::make_unique<FRAMEWORK::RelationMapper>(this);
}

EntityDataModel::EntityDataModel(std::shared_ptr<BaseEntity> be, Authentication& auth)
    :EntityModel(std::move(be))
    ,m_relation_mapper{nullptr}
{
    dbManager = auth.connect_to_server();
    m_relation_mapper = std::make_unique<FRAMEWORK::RelationMapper>(this);
}

EntityDataModel::EntityDataModel(std::shared_ptr<BaseEntity> baseEntity)
    :EntityModel(std::move(baseEntity))
    ,dbManager{}
    ,m_relation_mapper{nullptr}
{
    dbManager = std::make_unique<PostgresDatabaseManager>();
    m_relation_mapper = std::make_unique<FRAMEWORK::RelationMapper>(this);
}

void EntityDataModel::make_relation_mapper()
{
    m_relation_mapper = std::make_unique<FRAMEWORK::RelationMapper>(this);
}

EntityDataModel::~EntityDataModel()
{
    //delete dbManager;
}

void EntityDataModel::populateEntities()
{
    if (dbManager->provider()->cacheSize() == 0 ) return;

    clearEntities();

    dbManager->provider()->cache()->first();

    do{
       auto e = dbManager->provider()->cache()->currentElement();
       auto ent = getEntity()->cloneAsShared();

       ent->baseMapFields(e);

       ent->afterMapping(*ent.get());

       addEntity(std::move(ent));

       dbManager->provider()->cache()->next();


    }while(!dbManager->provider()->cache()->isLast());

}

void EntityDataModel::populateMToMDetails()
{
    std::vector<int> ids;
    IteratorEntityRecords it = vecBegin();
    for (; it != vecEnd(); ++it){
        //ManyToMany* mtom = dynamic_cast<ManyToMany*>(std::get<1>(*it).get());
        ManyToMany* mtom = dynamic_cast<ManyToMany*>((std::get<1>(*it)).get());
        ids.push_back(mtom->detailId()->value());
    }

}

const std::unique_ptr<BaseDatabaseManager> &EntityDataModel::getDBManager() const
{
    return dbManager;
}

int EntityDataModel::createEntity(std::shared_ptr<BaseEntity> entity)
{
    int id = -1;
    try{
        id = dbManager->createEntity(*entity.get());
    } catch (DatabaseException& de) {
        showMessage(de.errorMessage());
    }

    if (id > 0){
        entity->setId(id);
        addEntity(std::move(entity)); // entity final resting place
    }

    return id;
}

int EntityDataModel::createEntityDB(const BaseEntity& entity)
{
    return dbManager->createEntity(entity);
}

void EntityDataModel::updateEntity(const BaseEntity& updated_entity)
{
    if (updated_entity.id() > 0)
    {
        dbManager->updateEntity(updated_entity);
    }
}

void EntityDataModel::update_entity(const BaseEntity* new_entity)
{
    deleteFromModel();
    std::shared_ptr<BaseEntity> shd_entity(const_cast<BaseEntity*>(new_entity));
    addEntity(std::move(shd_entity));
}

void EntityDataModel::deleteEntity(const BaseEntity& entity)
{
    // entities with ids>0 have already been save in database
    if (entity.id() > 0)
        dbManager->deleteEntity(entity);
}

void EntityDataModel::deleteEntityByValue(std::tuple<ColumnName, ColumnValue> value)
{
    dbManager->deleteEntityByValue(entityTableName(), value);
}

void EntityDataModel::deleteMarkedEntities()
{
}

void EntityDataModel::all()
{
    if (dbManager->fetchAll(*(getEntity())) > 0){
        populateEntities();
    }

}

void EntityDataModel::cacheEntity(std::shared_ptr<BaseEntity> entity)
{
    addEntity(std::move(entity));
}

size_t EntityDataModel::count()
{
    return entitiesCount();
}

bool EntityDataModel::is_empty()
{
    auto provider = dbManager->provider();
    return (provider->cacheSize() == 0) ? true : false;
}

void EntityDataModel::searchByStr(std::tuple<std::string, std::string> searchItem)
{
    if (dbManager->searchByStr(*(getEntity()), searchItem) > 0)
        populateEntities();
}

void EntityDataModel::searchByInt(std::tuple<std::string, std::string, int> searchItem)
{
    if (dbManager->searchByInt(*(getEntity()), searchItem) > 0)
        populateEntities();
}

void EntityDataModel::search(const std::string searchFilter)
{
    if (dbManager->search(*(getEntity()), searchFilter) > 0)
        populateEntities();
}

void EntityDataModel::search_with_filter(const std::string filter)
{
    if (dbManager->search_with_filter(*(getEntity()), filter) > 0)
        populateEntities();
}

void EntityDataModel::starts_with(std::tuple<std::string, std::string> search_item)
{
    if (dbManager->starts_with(*(getEntity()), search_item) > 0)
        populateEntities();
}

void EntityDataModel::starts_with_view(std::tuple<std::string, std::string>search_item)
{
    if (std::get<1>(search_item) == "*"){
        move_from_temp();
    }else{
        move_to_temp();
        filter_by(search_item);
    }
}

std::string EntityDataModel::make_insert_stmt(const BaseEntity &entity)
{
    return dbManager->make_insert_stmt(entity);
}

void EntityDataModel::executeRawSQL(const std::string sql)
{
    dbManager->executeRawSQL( sql );
}

void EntityDataModel::execute_raw_sql_mapped(const std::string sql)
{
    int size=0;

    try {
        size = dbManager->readRaw( sql );

    } catch (PostgresException& pe) {
        throw;
    }

    populateEntities();
}

int EntityDataModel::insert_returning_id(const std::string sql)
{
    return dbManager->insert_returning_id( sql );
}

int EntityDataModel::readRaw(const std::string sql)
{

    return dbManager->readRaw( sql );
}

void EntityDataModel::getById(std::tuple<std::string, std::string, int> searchItem)
{
    if (dbManager->searchByInt(*(getEntity()), searchItem) > 0){
        dbManager->provider()->cache()->first();
        auto e = dbManager->provider()->cache()->currentElement();
        mapEntity(e, *(getEntity()));
    }
}

void EntityDataModel::mapEntity(StringMap* map, BaseEntity& entity)
{
        for(auto& [field, value] : entity.mapping(map))
            entity.setValueByField(*field, value);
}

