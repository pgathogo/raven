   #include "audio_store.h"

AudioStore::AudioStore()
{
   m_store_name = createField<StringField>("store_name", "Store Name:");
   m_store_path = createField<StringField>("store_path", "Store Path:");
   m_store_type = createField<StringField>("store_type", "Store Type");

   m_header << stoq(m_store_name->fieldName()) << stoq(m_store_path->fieldName());
   setTableName("rave_audiostore");
}

AudioStore::~AudioStore() {}

StringField* AudioStore::store_name() const
 {
    return m_store_name;
 }

StringField* AudioStore::store_path() const
 {
    return m_store_path;
 }

StringField* AudioStore::store_type()
 {
    return m_store_type;
 }

void AudioStore::set_store_name(const std::string sn)
 {
    m_store_name->setValue(sn);
 }

void AudioStore::set_store_path(const std::string sp)
 {
    m_store_path->setValue(sp);
 }

void AudioStore::set_store_type(const std::string st)
 {
    m_store_type->setValue(st);
 }

std::string AudioStore::tableName() const
 {
    return m_table_name;
 }

void AudioStore::setTableName(const std::string table_name)
 {
    m_table_name = table_name;
 }

std::unique_ptr<BaseEntity> AudioStore::mapFields(StringMap* raw_entity)
 {
    return nullptr;
 }

std::vector<std::string> AudioStore::tableViewColumns() const
 {
     return tableViewCols<std::string>(
         store_name()->displayName(),
         store_path()->displayName());
 }

std::vector<std::string> AudioStore::tableViewValues()
 {
    return tableViewColumns();
 }

QStringList AudioStore::tableHeaders() const
 {
    return m_header;
 }

std::string AudioStore::searchColumn() const
 {
    return store_path()->valueToString();
 }

 void AudioStore::populateEntity() {}

std::shared_ptr<BaseEntity> AudioStore::cloneAsShared()
 {
    return std::make_shared<AudioStore>();
 }

 void AudioStore::afterMapping(BaseEntity& entity){}