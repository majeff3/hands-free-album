#include "SvgValidation.h"
#include <windows.h>
#include <shlwapi.h>
#include <xmllite.h>
#include <winrt/base.h>
#include <unordered_map>
#include <vector>

#pragma comment(lib, "xmllite.lib")
#pragma comment(lib, "shlwapi.lib")

namespace album
{
    namespace
    {
        constexpr unsigned maxDepth=96;
        constexpr size_t maxElements=100000;

        [[noreturn]] void invalid() { throw winrt::hresult_error(WINCODEC_ERR_BADIMAGE); }

        std::wstring_view name(IXmlReader& reader)
        {
            wchar_t const* text{};
            UINT length{};
            if (FAILED(reader.GetQualifiedName(&text,&length))) invalid();
            return {text,length};
        }

        std::wstring_view value(IXmlReader& reader)
        {
            wchar_t const* text{};
            UINT length{};
            if (FAILED(reader.GetValue(&text,&length))) invalid();
            return length ? std::wstring_view{text,length} : std::wstring_view{};
        }

        // Each subtree occupies a consecutive range in document order. A short
        // chain of <use> elements can expand to far more nodes than the input.
        struct Element
        {
            size_t end;
            std::wstring reference;
        };
    }

    void validateSvg(std::string_view xml, std::stop_token stop)
    {
        winrt::com_ptr<IStream> stream;
        stream.attach(SHCreateMemStream(reinterpret_cast<BYTE const*>(xml.data()),UINT(xml.size())));
        if (!stream) throw std::bad_alloc();
        winrt::com_ptr<IXmlReader> reader;
        winrt::check_hresult(CreateXmlReader(__uuidof(IXmlReader),reader.put_void(),nullptr));
        // Permit the public SVG doctype, but never resolve external resources.
        winrt::check_hresult(reader->SetProperty(XmlReaderProperty_XmlResolver,0));
        winrt::check_hresult(reader->SetProperty(XmlReaderProperty_DtdProcessing,DtdProcessing_Parse));
        winrt::check_hresult(reader->SetProperty(XmlReaderProperty_MaxEntityExpansion,1024));
        winrt::check_hresult(reader->SetProperty(XmlReaderProperty_MaxElementDepth,maxDepth));
        if (FAILED(reader->SetInput(stream.get()))) invalid();

        std::vector<Element> nodes;
        std::vector<size_t> stack;
        std::unordered_map<std::wstring,size_t> ids;
        bool references=false;
        XmlNodeType type{};
        HRESULT status;
        while ((status=reader->Read(&type))==S_OK)
        {
            if (stop.stop_requested()) throw winrt::hresult_canceled();
            if (type==XmlNodeType_DocumentType && !value(*reader).empty()) invalid();
            if (type==XmlNodeType_EndElement)
            {
                if (stack.empty()) invalid();
                nodes[stack.back()].end=nodes.size();
                stack.pop_back();
            }
            if (type!=XmlNodeType_Element) continue;
            auto index=nodes.size();
            if (index>=maxElements || (!index && name(*reader)!=L"svg")) invalid();
            nodes.push_back({index+1,{}});
            if (!reader->IsEmptyElement()) stack.push_back(index);
            bool use=name(*reader)==L"use";
            for (auto hr=reader->MoveToFirstAttribute();hr==S_OK;hr=reader->MoveToNextAttribute())
            {
                auto key=name(*reader);
                if (key==L"id") ids.emplace(value(*reader),index);
                if (use && (key==L"href" || key==L"xlink:href"))
                {
                    auto href=value(*reader);
                    if (href.starts_with(L"#"))
                    {
                        nodes.back().reference=href.substr(1);
                        references=true;
                    }
                }
            }
            reader->MoveToElement();
        }
        if (status!=S_FALSE || nodes.empty() || !stack.empty()) invalid();
        if (!references) return;
        size_t expanded=0;
        auto visit=[&](auto&& self,size_t index,unsigned depth)->void {
            if (depth>maxDepth || ++expanded>maxElements) invalid();
            auto const& node=nodes[index];
            if (!node.reference.empty())
                if (auto target=ids.find(node.reference); target!=ids.end()) self(self,target->second,depth+1);
            for (size_t child=index+1;child<node.end;child=nodes[child].end) self(self,child,depth+1);
        };
        visit(visit,0,1);
    }
}
