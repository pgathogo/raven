#pragma once

#include "baseentity.h"

class StringField;

class AudioStore : public BaseEntity
{
public:
    AudioStore();
    ~AudioStore();

    StringField* store_name() const;
    StringField* store_path() const;
    StringField* store_type();

    void set_store_name(const std::string);
    void set_store_path(const std::string);
    void set_store_type(const std::string);

    std::string tableName() const override;
    void setTableName(const std::string table_name) override;
    std::unique_ptr<BaseEntity> mapFields(StringMap* raw_entity) override;

    std::vector<std::string> tableViewColumns() const override;
    std::vector<std::string> tableViewValues() override;
    QStringList tableHeaders() const override;

    std::string searchColumn() const override;
    void populateEntity() override;

    std::shared_ptr<BaseEntity> cloneAsShared() override;
    void afterMapping(BaseEntity& entity) override;

private:

    StringField* m_store_name;
    StringField* m_store_path;
    StringField* m_store_type;

    QStringList m_header;
    std::string m_table_name;

};
