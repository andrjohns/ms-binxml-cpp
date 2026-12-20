// Saves Analysis Services responses as fixtures: the bytes ADOMD.NET reads after removing DIME framing and encryption.
// Usage: dotnet capture.dll HOST:PORT OUTDIR   (msasxpress.dll, from Power BI Desktop's bin, next to capture.dll)
using System;
using System.Collections.Generic;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security;
using System.Text;
using Microsoft.AnalysisServices.AdomdClient;

static class Program
{
    const BindingFlags Any = BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance;
    const string ExecuteAction = "urn:schemas-microsoft-com:xml-analysis:Execute";
    const string DiscoverAction = "urn:schemas-microsoft-com:xml-analysis:Discover";

    record Request(string Name, string Action, string Body);

    static Request Dax(string name, string query) => Execute(name, query, "Tabular");

    static Request Execute(string name, string statement, string format) => new(name, ExecuteAction,
        $"<Execute xmlns=\"urn:schemas-microsoft-com:xml-analysis\"><Command><Statement>{SecurityElement.Escape(statement)}</Statement></Command>" +
        $"<Properties><PropertyList><Catalog>{{catalog}}</Catalog><Format>{format}</Format></PropertyList></Properties></Execute>");

    static Request Discover(string name, string requestType, string restrictions = "") => new(name, DiscoverAction,
        $"<Discover xmlns=\"urn:schemas-microsoft-com:xml-analysis\"><RequestType>{requestType}</RequestType>" +
        $"<Restrictions><RestrictionList>{restrictions}</RestrictionList></Restrictions>" +
        "<Properties><PropertyList><Catalog>{catalog}</Catalog></PropertyList></Properties></Discover>");

    // Queries assume the AdventureWorks sample model. Keep responses small: every byte is committed.
    static readonly Request[] Requests =
    {
        Dax("dax_product", "EVALUATE TOPN(5, 'Product', 'Product'[ProductKey], ASC) ORDER BY 'Product'[ProductKey]"),
        Dax("dax_date", "EVALUATE TOPN(5, 'Date', 'Date'[DateKey], ASC) ORDER BY 'Date'[DateKey]"),
        Dax("dax_customer", "EVALUATE TOPN(10, 'Customer', 'Customer'[CustomerKey], ASC) ORDER BY 'Customer'[CustomerKey]"),
        Dax("dax_sales_by_year", """
            EVALUATE SUMMARIZECOLUMNS('Date'[Fiscal Year], 'Product'[Category],
                "Sales", SUM(Sales[Sales Amount]), "Qty", SUM(Sales[Order Quantity (base)]), "Lines", COUNTROWS(Sales))
            ORDER BY 'Date'[Fiscal Year], 'Product'[Category]
            """),
        Dax("dax_scalar_types", """
            EVALUATE ROW(
                "Int", 42, "NegInt", -9223372036854775807, "Double", 1.5, "Huge", 1E+308, "Tiny", 1E-300,
                "Currency", CURRENCY(12.3456), "NegCurrency", CURRENCY(-0.0001), "Bool", TRUE(), "False", FALSE(),
                "Date", DATE(2024, 2, 29), "DateTime", DATE(2024, 2, 29) + TIME(13, 45, 30), "Epoch", DATE(1899, 12, 30),
                "Blank", BLANK(), "Empty", "", "Unicode", "Grüße € " & UNICHAR(128512), "Markup", "<a href=""x"">&amp;</a>",
                "Whitespace", " lead" & UNICHAR(9) & "tab" & UNICHAR(10) & "line ")
            """),
        Dax("dax_blank_rows", "EVALUATE { (1, BLANK(), \"a\"), (BLANK(), 2.5, BLANK()), (3, 3.5, \"c\") }"),
        Dax("dax_empty_table", "EVALUATE FILTER('Product', 'Product'[ProductKey] < 0)"),
        Dax("dax_measures", """
            EVALUATE SUMMARIZECOLUMNS('Sales Territory'[Group],
                "Sales", [Sales], "Orders", [Orders], "Profit %", [Profit %], "Avg per order", [Average Sales per Order])
            ORDER BY 'Sales Territory'[Group]
            """),
        Dax("dax_error", "EVALUATE ROW(\"x\", ERROR(\"deliberate error\"))"),
        Execute("mdx_cellset", """
            SELECT {[Measures].[Sales], [Measures].[Orders], [Measures].[Profit %]} ON COLUMNS,
                NON EMPTY [Product].[Category].[Category].MEMBERS ON ROWS
            FROM [Model] CELL PROPERTIES VALUE, FORMATTED_VALUE, FORMAT_STRING
            """, "Multidimensional"),
        Execute("dmv_columns", "SELECT [TableID], [ExplicitName], [ExplicitDataType], [IsHidden], [ModifiedTime] FROM $SYSTEM.TMSCHEMA_COLUMNS WHERE [TableID] < 20", "Tabular"),
        Discover("discover_catalogs", "DBSCHEMA_CATALOGS"),
        Discover("discover_cubes", "MDSCHEMA_CUBES"),
        Discover("discover_tables", "TMSCHEMA_TABLES"),
        Discover("discover_schema_rowsets", "DISCOVER_SCHEMA_ROWSETS"),  // not DISCOVER_PROPERTIES: it returns the user name
    };

    // Sent with transport compression: pbi_NAME.xpr holds the frames, pbi_NAME.bin msasxpress.dll's output.
    static readonly Request[] CompressedRequests =
    {
        Dax("xpress_product", "EVALUATE TOPN(5, 'Product', 'Product'[ProductKey], ASC) ORDER BY 'Product'[ProductKey]"),
        // Over 64 KiB, so two frames, in one value: a rowset that size gives a ~750 KB dump.
        Dax("xpress_text", """
            EVALUATE ROW("Customers", CONCATENATEX(TOPN(1400, 'Customer', 'Customer'[CustomerKey], ASC),
                'Customer'[Customer] & ", " & 'Customer'[City], "; ", 'Customer'[CustomerKey], ASC))
            """),
    };

    static object Field(object o, string name)
    {
        for (Type? t = o.GetType(); t != null; t = t.BaseType)
        {
            if (t.GetField(name, Any) is FieldInfo f)
            {
                return f.GetValue(o) ?? throw new InvalidOperationException(name + " is null");
            }
        }
        throw new MissingFieldException(o.GetType().FullName, name);
    }

    static object? Call(object o, string name, params object[] args) => o.GetType().GetMethod(name, Any)!.Invoke(o, args);

    // Writes through ADOMD's XmlaStream; reads the transport beneath its compression layer.
    static byte[] Send(Stream xmla, Request request, string catalog, string expectedType)
    {
        string envelope = "<Envelope xmlns=\"http://schemas.xmlsoap.org/soap/envelope/\"><Body>" +
            request.Body.Replace("{catalog}", SecurityElement.Escape(catalog)) + "</Body></Envelope>";
        Call(xmla, "WriteSoapActionHeader", $"SOAPAction: \"{request.Action}\"");
        byte[] bytes = new UTF8Encoding(false).GetBytes(envelope);
        xmla.Write(bytes, 0, bytes.Length);
        Call(xmla, "WriteEndOfMessage");
        Stream transport = (Stream)Field(xmla, "baseXmlaStream");
        string type = Call(transport, "GetResponseDataType")!.ToString()!;
        using MemoryStream response = new MemoryStream();
        transport.CopyTo(response);
        if (type != expectedType)
        {
            throw new InvalidDataException($"{request.Name}: server sent {type}, not {expectedType}");
        }
        return response.ToArray();
    }

    [DllImport("msasxpress.dll")]
    static extern IntPtr DecompressInit();

    [DllImport("msasxpress.dll")]
    static extern int Decompress(IntPtr handle, byte[] input, int inputSize, byte[] output, int outputSize, int bytesToDecompress);

    [DllImport("msasxpress.dll")]
    static extern void DecompressClose(IntPtr handle);

    // Reference decompression with ADOMD.NET's library, independent of binxml::decompress_xpress.
    static byte[] Decompress(byte[] frames)
    {
        IntPtr handle = DecompressInit();
        try
        {
            using MemoryStream plain = new MemoryStream();
            int pos = 0;
            while (pos < frames.Length)
            {
                int orig = BitConverter.ToInt32(frames, pos);
                int comp = BitConverter.ToInt32(frames, pos + 4);
                pos += 8;
                if (comp > 0 && comp < orig)
                {
                    byte[] block = new byte[orig];
                    if (Decompress(handle, frames[pos..(pos + comp)], comp, block, orig, orig) != orig)
                    {
                        throw new InvalidDataException($"msasxpress.dll failed on the frame at {pos - 8}");
                    }
                    plain.Write(block);
                    pos += comp;
                }
                else
                {
                    plain.Write(frames, pos, orig);
                    pos += orig;
                }
            }
            return plain.ToArray();
        }
        finally
        {
            DecompressClose(handle);
        }
    }

    static void Capture(string server, Request[] requests, bool compressed, string outDir)
    {
        string compression = compressed ? "Compressed" : "None";
        using AdomdConnection connection = new AdomdConnection($"Data Source={server};Transport Compression={compression};Protocol Format=Binary");
        connection.Open();
        Stream xmla = (Stream)Field(Field(Field(connection, "xmlaClientProvider"), "client"), "xmlaStream");
        foreach (Request request in requests)
        {
            byte[] response = Send(xmla, request, connection.Database, compressed ? "CompressedBinaryXml" : "BinaryXml");
            byte[] plain = compressed ? Decompress(response) : response;
            if (plain.Length < 2 || plain[0] != 0xDF || plain[1] != 0xFF)
            {
                throw new InvalidDataException($"{request.Name}: response has no MS-BINXML signature");
            }
            string stem = Path.Combine(outDir, $"pbi_{request.Name}");
            File.WriteAllBytes(stem + ".bin", plain);
            if (compressed)
            {
                File.WriteAllBytes(stem + ".xpr", response);
            }
            Console.WriteLine($"pbi_{request.Name}  {response.Length} bytes");
        }
    }

    static int Main(string[] args)
    {
        if (args.Length != 2)
        {
            Console.Error.WriteLine("usage: capture HOST:PORT OUTDIR");
            return 2;
        }
        // Must be set before ADOMD.NET loads its client configuration.
        Environment.SetEnvironmentVariable("MS_AS_BinaryXmlSupport", "Forced");
        Directory.CreateDirectory(args[1]);
        Capture(args[0], Requests, false, args[1]);
        Capture(args[0], CompressedRequests, true, args[1]);
        return 0;
    }
}
