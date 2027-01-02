// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PVValue.cpp
 * @brief The value tree (PVValue.h): nodes found or created by dotted path.
 */
#include "PVValue.h"

#include <sstream>
#include <cstdlib>

/** @brief An empty value: a root structure with no fields. */
PVValue::PVValue()
{
    root.kind = Kind::Structure;
}

namespace
{
/**
 * @brief Structures merge member by member; arrays and scalar leaves replace
 *        the target's value whole.
 *
 * An empty source node changes nothing.
 */
void mergeNode(PVValue::Node& target, const PVValue::Node& source)
{
    if(source.kind == PVValue::Kind::None)
        return;

    if(source.kind == PVValue::Kind::Structure)
    {
        if(target.kind != PVValue::Kind::Structure)
        {
            target = source;
            return;
        }
        for(std::map<std::string, PVValue::Node>::const_iterator it =
                source.children.begin(); it != source.children.end(); ++it)
        {
            mergeNode(target.children[it->first], it->second);
        }
        return;
    }

    /* Arrays and scalar leaves are complete replacement values. */
    target = source;
}
}

void PVValue::mergeFrom(const PVValue& source)
{
    mergeNode(root, source.root);
}

PVValue::Node* PVValue::ensureNode(const std::string& path)
{
    return findOrCreate(path);
}



/** @brief Split one path part "name[index]" into the name and the index. */
bool PVValue::parseArrayIndex(
    const std::string& part,
    std::string& name,
    size_t& index)
{
    size_t open = part.find('[');

    if(open == std::string::npos)
        return false;

    size_t close = part.find(']', open + 1);

    if(close == std::string::npos)
        return false;

    if(close != part.size() - 1)
        return false;

    name = part.substr(0, open);

    if(name.empty())
        return false;

    std::string indexText =
        part.substr(
            open + 1,
            close - open - 1);

    if(indexText.empty())
        return false;

    char* end = 0;

    unsigned long value =
        std::strtoul(
            indexText.c_str(),
            &end,
            10);

    if(!end || *end != '\0')
        return false;

    index =
        static_cast<size_t>(value);

    return true;
}


/**
 * @brief The node at a dotted path ("alarm.severity", "arr[2].x"), creating the
 *        missing nodes on the way.
 *
 * An index "[i]" is only for structure arrays (the element structures are
 * created up to i); null on a kind clash.
 */
PVValue::Node* PVValue::findOrCreate(
    const std::string& path)
{
    if(path.empty())
        return &root;

    Node* current = &root;

    std::stringstream ss(path);
    std::string part;

    while(std::getline(ss, part, '.'))
    {
        if(part.empty())
            return 0;

        /*
         * Check for:
         *
         * name[index]
         */
        std::string name;
        size_t index = 0;

        if(parseArrayIndex(
               part,
               name,
               index))
        {
            /*
             * Find/create the array node.
             */
            std::map<std::string, Node>::iterator it =
                current->children.find(name);

            if(it == current->children.end())
            {
                Node node;

                node.kind =
                    Kind::StructureArray;

                it = current->children.insert(
                    std::make_pair(name, node)).first;
            }

            Node* arrayNode =
                &it->second;

            /*
             * It must be a structure array.
             */
            if(arrayNode->kind !=
               Kind::StructureArray)
            {
                return 0;
            }

            /*
             * Grow array as necessary.
             */
            if(index >=
               arrayNode->structureArrayValue.size())
            {
                arrayNode->structureArrayValue.resize(
                    index + 1);

                for(size_t i = 0;
                    i < arrayNode->structureArrayValue.size();
                    ++i)
                {
                    if(arrayNode->structureArrayValue[i].kind ==
                       Kind::None)
                    {
                        arrayNode->structureArrayValue[i].kind =
                            Kind::Structure;
                    }
                }
            }

            current =
                &arrayNode->structureArrayValue[index];

            continue;
        }

        /*
         * Normal structure member.
         */
        std::map<std::string, Node>::iterator it =
            current->children.find(part);

        if(it == current->children.end())
        {
            Node node;

            node.kind =
                Kind::Structure;

            it = current->children.insert(
                std::make_pair(part, node)).first;
        }

        current =
            &it->second;
    }

    return current;
}


/** @brief The node at a dotted path, or null if any part is missing. */
PVValue::Node* PVValue::find(
    const std::string& path)
{
    if(path.empty())
        return &root;

    Node* current = &root;

    std::stringstream ss(path);
    std::string part;

    while(std::getline(ss, part, '.'))
    {
        if(part.empty())
            return 0;

        std::string name;
        size_t index = 0;

        if(parseArrayIndex(
               part,
               name,
               index))
        {
            std::map<std::string, Node>::iterator it =
                current->children.find(name);

            if(it == current->children.end())
                return 0;

            Node* arrayNode =
                &it->second;

            if(arrayNode->kind !=
               Kind::StructureArray)
            {
                return 0;
            }

            if(index >=
               arrayNode->structureArrayValue.size())
            {
                return 0;
            }

            current =
                &arrayNode->structureArrayValue[index];

            continue;
        }

        std::map<std::string, Node>::iterator it =
            current->children.find(part);

        if(it == current->children.end())
            return 0;

        current =
            &it->second;
    }

    return current;
}


/** @brief The same, read-only. */
const PVValue::Node* PVValue::find(
    const std::string& path) const
{
    if(path.empty())
        return &root;

    const Node* current = &root;

    std::stringstream ss(path);
    std::string part;

    while(std::getline(ss, part, '.'))
    {
        if(part.empty())
            return 0;

        std::string name;
        size_t index = 0;

        if(parseArrayIndex(
               part,
               name,
               index))
        {
            std::map<std::string, Node>::const_iterator it =
                current->children.find(name);

            if(it == current->children.end())
                return 0;

            const Node* arrayNode =
                &it->second;

            if(arrayNode->kind !=
               Kind::StructureArray)
            {
                return 0;
            }

            if(index >=
               arrayNode->structureArrayValue.size())
            {
                return 0;
            }

            current =
                &arrayNode->structureArrayValue[index];

            continue;
        }

        std::map<std::string, Node>::const_iterator it =
            current->children.find(part);

        if(it == current->children.end())
            return 0;

        current =
            &it->second;
    }

    return current;
}


/**
 * @brief The setters below all work the same way: find or create the node at
 *        path and give it this kind and value.
 */
bool PVValue::setBool(
    const std::string& path,
    bool value)
{
    Node* node =
        findOrCreate(path);

    if(!node)
        return false;

    node->kind =
        Kind::Bool;

    node->boolValue =
        value;

    return true;
}


/**
 * @brief Set the value at a dotted path ("display.limitLow") to a 32-bit
 *        integer, creating the path and replacing the node's kind.
 *
 * @return false when the path cannot be created (it runs through a node that is not a structure)
 */
bool PVValue::setInt32(
    const std::string& path,
    int32_t value)
{
    Node* node =
        findOrCreate(path);

    if(!node)
        return false;

    node->kind =
        Kind::Int32;

    node->int32Value =
        value;

    return true;
}


/**
 * @brief Set the value at a dotted path ("display.limitLow") to a 64-bit
 *        integer, creating the path and replacing the node's kind.
 *
 * @return false when the path cannot be created (it runs through a node that is not a structure)
 */
bool PVValue::setInt64(
    const std::string& path,
    int64_t value)
{
    Node* node =
        findOrCreate(path);

    if(!node)
        return false;

    node->kind =
        Kind::Int64;

    node->int64Value =
        value;

    return true;
}


/**
 * @brief Set the value at a dotted path ("display.limitLow") to a double,
 *        creating the path and replacing the node's kind.
 *
 * @return false when the path cannot be created (it runs through a node that is not a structure)
 */
bool PVValue::setFloat64(
    const std::string& path,
    double value)
{
    Node* node =
        findOrCreate(path);

    if(!node)
        return false;

    node->kind =
        Kind::Float64;

    node->float64Value =
        value;

    return true;
}


/**
 * @brief Set the value at a dotted path ("display.limitLow") to a string,
 *        creating the path and replacing the node's kind.
 *
 * @return false when the path cannot be created (it runs through a node that is not a structure)
 */
bool PVValue::setString(
    const std::string& path,
    const std::string& value)
{
    Node* node =
        findOrCreate(path);

    if(!node)
        return false;

    node->kind =
        Kind::String;

    node->stringValue =
        value;

    return true;
}


/**
 * @brief Set the value at a dotted path ("display.limitLow") to a string array,
 *        creating the path and replacing the node's kind.
 *
 * @return false when the path cannot be created (it runs through a node that is not a structure)
 */
bool PVValue::setStringArray(
    const std::string& path,
    const std::vector<std::string>& value)
{
    Node* node =
        findOrCreate(path);

    if(!node)
        return false;

    node->kind =
        Kind::StringArray;

    node->stringArrayValue =
        value;

    return true;
}

/**
 * @brief Set the value at a dotted path ("display.limitLow") to a double array,
 *        creating the path and replacing the node's kind.
 *
 * @return false when the path cannot be created (it runs through a node that is not a structure)
 */
bool PVValue::setDoubleArray(
    const std::string& path,
    const std::vector<double>& value)
{
    Node* node =
        findOrCreate(path);

    if(!node)
        return false;

    node->kind =
        Kind::DoubleArray;

    node->doubleArrayValue =
        value;

    return true;
}

bool PVValue::setRawArray(const std::string& path, uint8_t elementCode,
                          const std::vector<uint8_t>& bytes)
{
    return setRawArray(path, elementCode, bytes.empty() ? 0 : &bytes[0], bytes.size());
}

bool PVValue::setRawArray(const std::string& path, uint8_t elementCode,
                          const void* bytes, std::size_t size)
{
    Node* node = findOrCreate(path);
    if(node == 0)
        return false;
    node->kind = Kind::RawArray;
    node->elementCode = elementCode;
    const uint8_t* begin = static_cast<const uint8_t*>(bytes);
    node->rawBytes.assign(begin, begin + size);
    return true;
}

bool PVValue::setUnion(const std::string& path, const std::string& member,
                       const Node& memberValue)
{
    Node* node = findOrCreate(path);
    if(node == 0)
        return false;
    node->kind = Kind::Union;
    node->children.clear();
    node->unionSelector = member;
    if(!member.empty())
        node->children[member] = memberValue;
    return true;
}

bool PVValue::setVariant(const std::string& path, const Node& content)
{
    Node* node = findOrCreate(path);
    if(node == 0)
        return false;
    node->kind = Kind::Variant;
    node->children.clear();
    if(content.kind != Kind::None)
        node->children[std::string()] = content;
    return true;
}
